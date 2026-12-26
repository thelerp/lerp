#pragma once

#include <QString>

#include <optional>

namespace lerp::greeter {

enum class AuthPhase {
  Idle,
  Creating,
  Prompting,
  Responding,
  Launching,
  Launched,
};

enum class AuthActionType {
  None,
  CancelSession,
  CreateSession,
  Respond,
  Launch,
};

struct AuthAction {
  AuthActionType type = AuthActionType::None;
  QString user;
  QString response;

  bool operator==(const AuthAction&) const = default;
};

struct AuthState {
  AuthPhase phase = AuthPhase::Idle;
  QString username;
  bool sessionActive = false;
  QString promptMessage;
  QString errorMessage;
  QString infoMessage;
  bool echoInput = false;
  std::optional<QString> queuedResponse;
  int failureCount = 0;

  [[nodiscard]] bool isBusy() const noexcept {
    return phase == AuthPhase::Creating || phase == AuthPhase::Responding ||
           phase == AuthPhase::Launching || phase == AuthPhase::Launched;
  }

  bool operator==(const AuthState&) const = default;
};

struct TransitionResult {
  AuthState state;
  AuthAction action;

  bool operator==(const TransitionResult&) const = default;
};

[[nodiscard]] AuthState createState(const QString& initialUser = {});
[[nodiscard]] TransitionResult selectUser(const AuthState& st, const QString& username);
[[nodiscard]] TransitionResult beginAuth(const AuthState& st,
                                         const std::optional<QString>& username = std::nullopt,
                                         const std::optional<QString>& pendingResponse = std::nullopt);
[[nodiscard]] TransitionResult submitInput(const AuthState& st, const QString& input);
[[nodiscard]] TransitionResult onAuthMessage(const AuthState& st,
                                             const QString& message,
                                             bool isError,
                                             bool responseRequired,
                                             bool echoResponse);
[[nodiscard]] TransitionResult onAuthFailure(const AuthState& st, const QString& message);
[[nodiscard]] TransitionResult onReadyToLaunch(const AuthState& st);
[[nodiscard]] TransitionResult onLaunched(const AuthState& st);
[[nodiscard]] TransitionResult onError(const AuthState& st, const QString& message);
[[nodiscard]] TransitionResult cancel(const AuthState& st);

} // namespace lerp::greeter
