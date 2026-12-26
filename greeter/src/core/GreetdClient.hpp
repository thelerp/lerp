#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <optional>
#include <vector>

namespace lerp::greeter {

// Native Unix-domain socket client implementing greetd's length-prefixed JSON IPC
// protocol ($GREETD_SOCK), plus a realistic preview mock mode.
class GreetdClient final : public QObject {
  Q_OBJECT
public:
  explicit GreetdClient(QObject* parent = nullptr);
  ~GreetdClient() override;

  void setSocketPath(const QString& path);
  [[nodiscard]] QString socketPath() const { return m_socketPath; }
  [[nodiscard]] bool isLiveAvailable() const;

  void setPreviewMode(bool enabled, bool mockFail = false, bool mock2fa = false);
  [[nodiscard]] bool isPreviewMode() const noexcept { return m_preview; }

  void createSession(const QString& username);
  void postAuthResponse(const std::optional<QString>& response);
  void startSession(const QStringList& cmd, const QStringList& env);
  void cancelSession();

  // Pure framing helpers (unit-testable)
  [[nodiscard]] static QByteArray encodeFrame(const QJsonObject& payload);
  [[nodiscard]] static std::vector<QJsonObject> decodeFrames(QByteArray& buffer, bool* protocolErr = nullptr);

signals:
  void authMessage(const QString& message, bool isError, bool responseRequired, bool echoResponse);
  void authFailure(const QString& message);
  void readyToLaunch();
  void launched();
  void protocolError(const QString& message);

private slots:
  void onReadyRead();
  void onSocketError(QLocalSocket::LocalSocketError err);
  void onMockTimer();

private:
  enum class PendingRequest {
    None,
    CreateSession,
    PostAuthResponse,
    StartSession,
    CancelSession,
  };

  bool ensureConnected();
  void sendRequest(const QJsonObject& req, PendingRequest kind);
  void handleResponse(const QJsonObject& obj);

  QLocalSocket* m_socket = nullptr;
  QByteArray m_readBuffer;
  QString m_socketPath;
  PendingRequest m_pending = PendingRequest::None;

  bool m_preview = false;
  bool m_mockFail = false;
  bool m_mock2fa = false;
  bool m_mock2faStage = false;
  QString m_mockLastResponse;
  QTimer m_mockTimer;
};

} // namespace lerp::greeter
