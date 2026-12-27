#include "PamAuthenticator.hpp"

#include <QDir>
#include <QMetaObject>

#include <pwd.h>
#include <security/pam_appl.h>
#include <strings.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>

namespace lerp::greeter {

namespace {

void secureZero(void* ptr, std::size_t len) noexcept {
  if (!ptr || len == 0) return;
#if defined(__GLIBC__) || defined(__linux__)
  ::explicit_bzero(ptr, len);
#else
  volatile unsigned char* p = static_cast<volatile unsigned char*>(ptr);
  while (len-- > 0) *p++ = 0;
#endif
}

struct PamConvContext {
  const SecureString* password = nullptr;
  bool passwordSupplied = false;
  QString lastError;
  QString lastInfo;
};

int pamConversationCallback(int numMsg,
                            const struct pam_message** msg,
                            struct pam_response** resp,
                            void* appdataPtr) {
  if (numMsg <= 0 || numMsg > PAM_MAX_NUM_MSG || !msg || !resp || !appdataPtr) {
    return PAM_CONV_ERR;
  }

  auto* ctx = static_cast<PamConvContext*>(appdataPtr);
  auto* replies = static_cast<struct pam_response*>(
      std::calloc(static_cast<std::size_t>(numMsg), sizeof(struct pam_response)));
  if (!replies) {
    return PAM_BUF_ERR;
  }

  auto freeReplies = [replies](int count) {
    for (int j = 0; j < count; ++j) {
      if (replies[j].resp) {
        secureZero(replies[j].resp, std::strlen(replies[j].resp));
        std::free(replies[j].resp);
      }
    }
    std::free(replies);
  };

  for (int i = 0; i < numMsg; ++i) {
    const struct pam_message* m = msg[i];
    if (!m) continue;

    switch (m->msg_style) {
      case PAM_PROMPT_ECHO_OFF: {
        if (ctx->passwordSupplied || !ctx->password) {
          freeReplies(i);
          return PAM_CONV_ERR;
        }
        ctx->passwordSupplied = true;
        const std::size_t len = ctx->password->size();
        char* copy = static_cast<char*>(std::malloc(len + 1));
        if (!copy) {
          freeReplies(i);
          return PAM_BUF_ERR;
        }
        if (len > 0) {
          std::memcpy(copy, ctx->password->data(), len);
        }
        copy[len] = '\0';
        replies[i].resp = copy;
        replies[i].resp_retcode = 0;
        break;
      }
      case PAM_PROMPT_ECHO_ON:
        freeReplies(i);
        return PAM_CONV_ERR;
      case PAM_ERROR_MSG:
        if (m->msg && m->msg[0] != '\0') {
          ctx->lastError = QString::fromLocal8Bit(m->msg).trimmed();
        }
        break;
      case PAM_TEXT_INFO:
        if (m->msg && m->msg[0] != '\0') {
          ctx->lastInfo = QString::fromLocal8Bit(m->msg).trimmed();
        }
        break;
      default:
        break;
    }
  }

  *resp = replies;
  return PAM_SUCCESS;
}

} // namespace

SecureString::SecureString(std::string_view value) {
  if (!value.empty()) {
    m_buf = std::make_unique<char[]>(value.size() + 1);
    std::memcpy(m_buf.get(), value.data(), value.size());
    m_buf[value.size()] = '\0';
    m_len = value.size();
  }
}

SecureString::~SecureString() {
  wipe();
}

SecureString::SecureString(SecureString&& other) noexcept
    : m_buf(std::move(other.m_buf))
    , m_len(std::exchange(other.m_len, 0)) {}

SecureString& SecureString::operator=(SecureString&& other) noexcept {
  if (this != &other) {
    wipe();
    m_buf = std::move(other.m_buf);
    m_len = std::exchange(other.m_len, 0);
  }
  return *this;
}

void SecureString::wipe() noexcept {
  if (m_buf && m_len > 0) {
    secureZero(m_buf.get(), m_len);
  }
  m_buf.reset();
  m_len = 0;
}

void wipeQString(QString& str) noexcept {
  if (!str.isEmpty()) {
    if (str.isDetached()) {
      secureZero(str.data(), static_cast<std::size_t>(str.size()) * sizeof(QChar));
    }
    str.clear();
  }
}

PamAuthenticator::PamAuthenticator(QObject* parent)
    : QObject(parent)
    , m_alive(std::make_shared<std::atomic<bool>>(true)) {}

PamAuthenticator::~PamAuthenticator() {
  m_alive->store(false);
  m_worker.request_stop();
  if (m_worker.joinable()) {
    m_worker.join();
  }
}

QString PamAuthenticator::currentUsername() {
  if (const struct passwd* pw = ::getpwuid(::getuid()); pw && pw->pw_name && pw->pw_name[0] != '\0') {
    return QString::fromLocal8Bit(pw->pw_name);
  }
  return qEnvironmentVariable("USER");
}

QString PamAuthenticator::resolvePamService(const QString& pamDir) {
  const QString customPath = QDir(pamDir).filePath(QStringLiteral("lerp-lock"));
  const QByteArray nativePath = customPath.toLocal8Bit();
  if (::access(nativePath.constData(), R_OK) == 0) {
    return QStringLiteral("lerp-lock");
  }
  return QStringLiteral("login");
}

PamAuthenticator::WorkerResult PamAuthenticator::runPamConversation(
    const std::string& service,
    const std::string& username,
    SecureString& password) const {
  WorkerResult res;
  if (username.empty()) {
    res.errorMessage = QStringLiteral("Unable to determine user account");
    password.wipe();
    return res;
  }

  PamConvContext ctx;
  ctx.password = &password;

  struct pam_conv conv {
      &pamConversationCallback,
      &ctx,
  };

  pam_handle_t* pamh = nullptr;
  int rc = ::pam_start(service.c_str(), username.c_str(), &conv, &pamh);
  if (rc != PAM_SUCCESS || !pamh) {
    res.errorMessage = QStringLiteral("Authentication service unavailable");
    password.wipe();
    return res;
  }

  rc = ::pam_authenticate(pamh, 0);
  password.wipe();

  if (rc == PAM_SUCCESS) {
    (void)::pam_setcred(pamh, PAM_REFRESH_CRED);
    res.success = true;
    res.infoMessage = ctx.lastInfo;
  } else {
    res.success = false;
    res.infoMessage = ctx.lastInfo;
    if (!ctx.lastError.isEmpty()) {
      res.errorMessage = ctx.lastError;
    } else if (rc == PAM_MAXTRIES) {
      res.errorMessage = QStringLiteral("Too many failed attempts");
    } else if (rc == PAM_AUTH_ERR || rc == PAM_CRED_INSUFFICIENT || rc == PAM_USER_UNKNOWN) {
      res.errorMessage = QStringLiteral("Incorrect password");
    } else {
      const char* pamMsg = ::pam_strerror(pamh, rc);
      res.errorMessage = (pamMsg && pamMsg[0] != '\0')
                             ? QString::fromLocal8Bit(pamMsg)
                             : QStringLiteral("Authentication failed");
    }
  }

  ::pam_end(pamh, rc);
  return res;
}

void PamAuthenticator::authenticate(QString password) {
  if (m_busy.exchange(true)) {
    wipeQString(password);
    return;
  }

  QByteArray utf8 = password.toUtf8();
  wipeQString(password);
  SecureString secret(utf8);
  if (!utf8.isEmpty()) {
    secureZero(utf8.data(), static_cast<std::size_t>(utf8.size()));
    utf8.clear();
  }

  const QString user = m_usernameOverride.isEmpty() ? currentUsername() : m_usernameOverride;
  const QString service = m_serviceOverride.isEmpty() ? resolvePamService() : m_serviceOverride;
  const bool isPreview = m_preview;
  const int minDelayMs = m_minFailureDelayMs;
  const std::string userStd = user.toStdString();
  const std::string serviceStd = service.toStdString();

  if (m_worker.joinable()) {
    m_worker.request_stop();
    m_worker.join();
  }

  auto alive = m_alive;
  m_worker = std::jthread([this, alive, isPreview, minDelayMs, userStd, serviceStd,
                           secret = std::move(secret)](std::stop_token st) mutable {
    const auto started = std::chrono::steady_clock::now();
    WorkerResult res;

    if (isPreview) {
      const bool ok = (secret.size() == 4 && std::memcmp(secret.data(), "lerp", 4) == 0) ||
                      (!userStd.empty() && secret.size() == userStd.size() &&
                       std::memcmp(secret.data(), userStd.data(), userStd.size()) == 0);
      secret.wipe();
      res.success = ok;
      if (!ok) {
        res.errorMessage = QStringLiteral("Incorrect password (preview: try \"lerp\")");
      }
    } else {
      res = runPamConversation(serviceStd, userStd, secret);
    }

    if (!res.success && minDelayMs > 0 && !st.stop_requested()) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - started);
      if (elapsed.count() < minDelayMs) {
        std::mutex waitMtx;
        std::unique_lock<std::mutex> lock(waitMtx);
        std::condition_variable_any cv;
        (void)cv.wait_for(lock, st, std::chrono::milliseconds(minDelayMs - elapsed.count()),
                          [&st]() { return st.stop_requested(); });
      }
    }

    if (st.stop_requested() || !alive->load()) return;

    QMetaObject::invokeMethod(
        this,
        [this, alive, res = std::move(res)]() {
          if (!alive->load()) return;
          m_busy.store(false);
          if (!res.infoMessage.isEmpty()) {
            emit infoMessage(res.infoMessage);
          }
          if (res.success) {
            emit authenticated();
          } else {
            emit authFailed(res.errorMessage.isEmpty() ? QStringLiteral("Incorrect password")
                                                       : res.errorMessage);
          }
        },
        Qt::QueuedConnection);
  });
}

} // namespace lerp::greeter
