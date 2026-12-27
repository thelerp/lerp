#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

#include <atomic>
#include <concepts>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

namespace lerp::greeter {

class SecureString final {
public:
  SecureString() = default;
  explicit SecureString(std::string_view value);
  template <std::same_as<QByteArray> T>
  explicit SecureString(const T& value)
      : SecureString(std::string_view(value.constData(), static_cast<std::size_t>(value.size()))) {}
  ~SecureString();

  SecureString(const SecureString&) = delete;
  SecureString& operator=(const SecureString&) = delete;
  SecureString(SecureString&& other) noexcept;
  SecureString& operator=(SecureString&& other) noexcept;

  [[nodiscard]] const char* c_str() const noexcept { return m_buf ? m_buf.get() : ""; }
  [[nodiscard]] const char* data() const noexcept { return m_buf ? m_buf.get() : ""; }
  [[nodiscard]] std::size_t size() const noexcept { return m_len; }
  [[nodiscard]] bool empty() const noexcept { return m_len == 0; }

  void wipe() noexcept;

private:
  std::unique_ptr<char[]> m_buf;
  std::size_t m_len = 0;
};

void wipeQString(QString& str) noexcept;

class PamAuthenticator final : public QObject {
  Q_OBJECT
public:
  explicit PamAuthenticator(QObject* parent = nullptr);
  ~PamAuthenticator() override;

  [[nodiscard]] static QString currentUsername();
  [[nodiscard]] static QString resolvePamService(
      const QString& pamDir = QStringLiteral("/etc/pam.d"));

  void setPreviewMode(bool preview) noexcept { m_preview = preview; }
  void setServiceOverride(const QString& service) { m_serviceOverride = service; }
  void setUsernameOverride(const QString& username) { m_usernameOverride = username; }
  void setMinFailureDelayMs(int ms) noexcept { m_minFailureDelayMs = ms; }

  [[nodiscard]] bool isBusy() const noexcept { return m_busy.load(); }

  void authenticate(QString password);

signals:
  void authenticated();
  void authFailed(const QString& message);
  void infoMessage(const QString& message);

private:
  struct WorkerResult {
    bool success = false;
    QString errorMessage;
    QString infoMessage;
  };

  WorkerResult runPamConversation(const std::string& service,
                                  const std::string& username,
                                  SecureString& password) const;

  bool m_preview = false;
  QString m_serviceOverride;
  QString m_usernameOverride;
  int m_minFailureDelayMs = 350;

  std::atomic<bool> m_busy{false};
  std::shared_ptr<std::atomic<bool>> m_alive;
  std::jthread m_worker;
};

} // namespace lerp::greeter
