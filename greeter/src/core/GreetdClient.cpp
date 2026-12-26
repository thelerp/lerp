#include "GreetdClient.hpp"

#include <QJsonArray>
#include <QJsonDocument>

#include <cstdint>
#include <cstring>

namespace lerp::greeter {

namespace {
constexpr std::uint32_t kMaxFrameBytes = 1024U * 1024U; // 1 MiB safety cap
} // namespace

GreetdClient::GreetdClient(QObject* parent)
    : QObject(parent)
    , m_socket(new QLocalSocket(this))
    , m_socketPath(qEnvironmentVariable("GREETD_SOCK")) {
  connect(m_socket, &QLocalSocket::readyRead, this, &GreetdClient::onReadyRead);
  connect(m_socket, &QLocalSocket::errorOccurred, this, &GreetdClient::onSocketError);

  m_mockTimer.setSingleShot(true);
  connect(&m_mockTimer, &QTimer::timeout, this, &GreetdClient::onMockTimer);
}

GreetdClient::~GreetdClient() {
  m_mockTimer.stop();
  if (m_socket && m_socket->state() != QLocalSocket::UnconnectedState) {
    m_socket->abort();
  }
}

void GreetdClient::setSocketPath(const QString& path) {
  if (m_socketPath == path) return;
  m_socketPath = path;
  if (m_socket->state() != QLocalSocket::UnconnectedState) {
    m_socket->abort();
  }
  m_readBuffer.clear();
}

bool GreetdClient::isLiveAvailable() const {
  return !m_preview && !m_socketPath.trimmed().isEmpty();
}

void GreetdClient::setPreviewMode(bool enabled, bool mockFail, bool mock2fa) {
  m_preview = enabled;
  m_mockFail = mockFail;
  m_mock2fa = mock2fa;
  m_mock2faStage = false;
  m_mockTimer.stop();
}

QByteArray GreetdClient::encodeFrame(const QJsonObject& payload) {
  const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
  const auto len = static_cast<std::uint32_t>(json.size());
  QByteArray frame(static_cast<qsizetype>(sizeof(std::uint32_t)) + json.size(), Qt::Uninitialized);
  std::memcpy(frame.data(), &len, sizeof(std::uint32_t));
  std::memcpy(frame.data() + sizeof(std::uint32_t), json.constData(), static_cast<std::size_t>(json.size()));
  return frame;
}

std::vector<QJsonObject> GreetdClient::decodeFrames(QByteArray& buffer, bool* protocolErr) {
  std::vector<QJsonObject> out;
  if (protocolErr) *protocolErr = false;

  while (buffer.size() >= static_cast<qsizetype>(sizeof(std::uint32_t))) {
    std::uint32_t len = 0;
    std::memcpy(&len, buffer.constData(), sizeof(std::uint32_t));
    if (len == 0 || len > kMaxFrameBytes) {
      buffer.clear();
      if (protocolErr) *protocolErr = true;
      break;
    }
    const qsizetype total = static_cast<qsizetype>(sizeof(std::uint32_t)) + static_cast<qsizetype>(len);
    if (buffer.size() < total) {
      break;
    }
    const QByteArray body = buffer.mid(static_cast<qsizetype>(sizeof(std::uint32_t)), static_cast<qsizetype>(len));
    buffer.remove(0, total);

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
      if (protocolErr) *protocolErr = true;
      break;
    }
    out.push_back(doc.object());
  }
  return out;
}

bool GreetdClient::ensureConnected() {
  if (m_socketPath.isEmpty()) {
    emit protocolError(QStringLiteral("GREETD_SOCK is not set"));
    return false;
  }
  if (m_socket->state() == QLocalSocket::ConnectedState) {
    return true;
  }
  m_readBuffer.clear();
  m_socket->connectToServer(m_socketPath);
  if (!m_socket->waitForConnected(2000)) {
    emit protocolError(QStringLiteral("Unable to connect to greetd: ") + m_socket->errorString());
    return false;
  }
  return true;
}

void GreetdClient::sendRequest(const QJsonObject& req, PendingRequest kind) {
  if (!ensureConnected()) return;
  m_pending = kind;
  const QByteArray frame = encodeFrame(req);
  if (m_socket->write(frame) != frame.size()) {
    emit protocolError(QStringLiteral("Failed to write greetd request"));
    return;
  }
  m_socket->flush();
}

void GreetdClient::createSession(const QString& username) {
  if (m_preview) {
    m_pending = PendingRequest::CreateSession;
    m_mock2faStage = false;
    m_mockTimer.start(160);
    return;
  }
  QJsonObject req;
  req.insert(QStringLiteral("type"), QStringLiteral("create_session"));
  req.insert(QStringLiteral("username"), username);
  sendRequest(req, PendingRequest::CreateSession);
}

void GreetdClient::postAuthResponse(const std::optional<QString>& response) {
  if (m_preview) {
    m_pending = PendingRequest::PostAuthResponse;
    m_mockLastResponse = response.value_or(QString{});
    m_mockTimer.start(220);
    return;
  }
  QJsonObject req;
  req.insert(QStringLiteral("type"), QStringLiteral("post_auth_message_response"));
  if (response.has_value()) {
    req.insert(QStringLiteral("response"), *response);
  }
  sendRequest(req, PendingRequest::PostAuthResponse);
}

void GreetdClient::startSession(const QStringList& cmd, const QStringList& env) {
  if (m_preview) {
    m_pending = PendingRequest::StartSession;
    m_mockTimer.start(80);
    return;
  }
  QJsonObject req;
  req.insert(QStringLiteral("type"), QStringLiteral("start_session"));
  QJsonArray cmdArr;
  for (const QString& c : cmd) cmdArr.append(c);
  req.insert(QStringLiteral("cmd"), cmdArr);
  QJsonArray envArr;
  for (const QString& e : env) envArr.append(e);
  req.insert(QStringLiteral("env"), envArr);
  sendRequest(req, PendingRequest::StartSession);
}

void GreetdClient::cancelSession() {
  if (m_preview) {
    m_mockTimer.stop();
    m_pending = PendingRequest::None;
    m_mock2faStage = false;
    return;
  }
  if (!isLiveAvailable()) return;
  QJsonObject req;
  req.insert(QStringLiteral("type"), QStringLiteral("cancel_session"));
  sendRequest(req, PendingRequest::CancelSession);
}

void GreetdClient::onReadyRead() {
  m_readBuffer.append(m_socket->readAll());
  bool err = false;
  const auto frames = decodeFrames(m_readBuffer, &err);
  if (err) {
    emit protocolError(QStringLiteral("Malformed greetd response frame"));
    return;
  }
  for (const QJsonObject& obj : frames) {
    handleResponse(obj);
  }
}

void GreetdClient::onSocketError(QLocalSocket::LocalSocketError /*err*/) {
  if (m_preview) return;
  if (m_pending != PendingRequest::None && m_pending != PendingRequest::CancelSession) {
    m_pending = PendingRequest::None;
    emit protocolError(m_socket->errorString());
  }
}

void GreetdClient::handleResponse(const QJsonObject& obj) {
  const QString type = obj.value(QStringLiteral("type")).toString();
  const PendingRequest completed = m_pending;
  m_pending = PendingRequest::None;

  if (type == QStringLiteral("success")) {
    if (completed == PendingRequest::StartSession) {
      emit launched();
    } else if (completed == PendingRequest::CreateSession ||
               completed == PendingRequest::PostAuthResponse) {
      emit readyToLaunch();
    }
    return;
  }

  if (type == QStringLiteral("auth_message")) {
    const QString msgType = obj.value(QStringLiteral("auth_message_type")).toString();
    const QString msg = obj.value(QStringLiteral("auth_message")).toString();
    if (msgType == QStringLiteral("secret")) {
      emit authMessage(msg, false, true, false);
    } else if (msgType == QStringLiteral("visible")) {
      emit authMessage(msg, false, true, true);
    } else if (msgType == QStringLiteral("info")) {
      emit authMessage(msg, false, false, false);
    } else if (msgType == QStringLiteral("error")) {
      emit authMessage(msg, true, false, false);
    } else {
      emit authMessage(msg, false, true, false);
    }
    return;
  }

  if (type == QStringLiteral("error")) {
    const QString errType = obj.value(QStringLiteral("error_type")).toString();
    const QString desc = obj.value(QStringLiteral("description")).toString();
    if (errType == QStringLiteral("auth_error")) {
      emit authFailure(desc.isEmpty() ? QStringLiteral("Incorrect password") : desc);
    } else {
      emit protocolError(desc.isEmpty() ? QStringLiteral("Greeter protocol error") : desc);
    }
  }
}

void GreetdClient::onMockTimer() {
  const PendingRequest kind = m_pending;
  m_pending = PendingRequest::None;

  if (kind == PendingRequest::CreateSession) {
    emit authMessage(QStringLiteral("Password:"), false, true, false);
    return;
  }

  if (kind == PendingRequest::PostAuthResponse) {
    const bool validSecret = m_mockLastResponse.isEmpty() ||
                             m_mockLastResponse == QStringLiteral("demo");
    if (m_mockFail || (!m_mock2faStage && !validSecret)) {
      m_mock2faStage = false;
      emit authFailure(QStringLiteral("Incorrect password"));
      return;
    }
    if (m_mock2fa && !m_mock2faStage) {
      m_mock2faStage = true;
      emit authMessage(QStringLiteral("Verification code:"), false, true, true);
      return;
    }
    m_mock2faStage = false;
    emit readyToLaunch();
    return;
  }

  if (kind == PendingRequest::StartSession) {
    emit launched();
  }
}

} // namespace lerp::greeter
