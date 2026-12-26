#include "GreeterState.hpp"

namespace lerp::greeter {

namespace {

AuthState resetToIdle(const AuthState& prev) {
  AuthState next = prev;
  next.phase = AuthPhase::Idle;
  next.sessionActive = false;
  next.promptMessage.clear();
  next.errorMessage.clear();
  next.infoMessage.clear();
  next.echoInput = false;
  next.queuedResponse.reset();
  return next;
}

} // namespace

AuthState createState(const QString& initialUser) {
  AuthState st;
  st.username = initialUser.trimmed();
  return st;
}

TransitionResult selectUser(const AuthState& st, const QString& username) {
  const QString clean = username.trimmed();
  if (st.phase == AuthPhase::Launching || st.phase == AuthPhase::Launched) {
    return {st, {}};
  }

  const bool shouldCancel = st.sessionActive && clean != st.username;
  AuthState next = st;
  next.username = clean;
  next.promptMessage.clear();
  next.errorMessage.clear();
  next.infoMessage.clear();
  next.echoInput = false;
  next.queuedResponse.reset();

  if (shouldCancel) {
    next.sessionActive = false;
    next.phase = AuthPhase::Idle;
    return {next, AuthAction{AuthActionType::CancelSession, {}, {}}};
  }
  return {next, {}};
}

TransitionResult beginAuth(const AuthState& st,
                           const std::optional<QString>& username,
                           const std::optional<QString>& pendingResponse) {
  const QString user = (username.has_value() ? *username : st.username).trimmed();
  if (user.isEmpty()) {
    AuthState next = st;
    next.errorMessage = QStringLiteral("Enter a username");
    next.failureCount += 1;
    return {next, {}};
  }
  if (st.phase == AuthPhase::Launching || st.phase == AuthPhase::Launched) {
    return {st, {}};
  }

  AuthState next = st;
  next.username = user;
  next.phase = AuthPhase::Creating;
  next.sessionActive = true;
  next.promptMessage.clear();
  next.errorMessage.clear();
  next.infoMessage.clear();
  next.echoInput = false;
  next.queuedResponse = pendingResponse;

  return {next, AuthAction{AuthActionType::CreateSession, user, {}}};
}

TransitionResult submitInput(const AuthState& st, const QString& input) {
  if (st.phase == AuthPhase::Idle) {
    return beginAuth(st, st.username, input);
  }
  if (st.phase == AuthPhase::Prompting) {
    AuthState next = st;
    next.phase = AuthPhase::Responding;
    next.errorMessage.clear();
    next.infoMessage.clear();
    next.queuedResponse.reset();
    return {next, AuthAction{AuthActionType::Respond, {}, input}};
  }
  return {st, {}};
}

TransitionResult onAuthMessage(const AuthState& st,
                               const QString& message,
                               bool isError,
                               bool responseRequired,
                               bool echoResponse) {
  const QString msg = message.trimmed();
  if (!responseRequired) {
    AuthState next = st;
    if (isError) {
      next.errorMessage = msg;
    } else {
      next.infoMessage = msg;
    }
    return {next, {}};
  }

  // Consume a password typed before create_session completed only for secret prompts.
  if (st.queuedResponse.has_value() && !echoResponse) {
    const QString queued = *st.queuedResponse;
    AuthState next = st;
    next.queuedResponse.reset();
    next.phase = AuthPhase::Responding;
    next.promptMessage = msg;
    next.echoInput = false;
    next.errorMessage.clear();
    return {next, AuthAction{AuthActionType::Respond, {}, queued}};
  }

  AuthState next = st;
  next.queuedResponse.reset();
  next.phase = AuthPhase::Prompting;
  next.promptMessage = msg;
  next.echoInput = echoResponse;
  if (isError) {
    next.errorMessage = msg;
  } else {
    next.infoMessage.clear();
  }
  return {next, {}};
}

TransitionResult onAuthFailure(const AuthState& st, const QString& message) {
  const QString msg = message.trimmed();
  AuthState next = resetToIdle(st);
  next.errorMessage = msg.isEmpty() ? QStringLiteral("Authentication failed") : msg;
  next.failureCount = st.failureCount + 1;
  return {next, {}};
}

TransitionResult onReadyToLaunch(const AuthState& st) {
  AuthState next = st;
  next.phase = AuthPhase::Launching;
  next.queuedResponse.reset();
  next.errorMessage.clear();
  next.infoMessage.clear();
  return {next, AuthAction{AuthActionType::Launch, {}, {}}};
}

TransitionResult onLaunched(const AuthState& st) {
  AuthState next = st;
  next.phase = AuthPhase::Launched;
  next.sessionActive = false;
  next.queuedResponse.reset();
  return {next, {}};
}

TransitionResult onError(const AuthState& st, const QString& message) {
  const QString msg = message.trimmed();
  AuthState next = resetToIdle(st);
  next.infoMessage = st.infoMessage;
  next.errorMessage = msg.isEmpty() ? QStringLiteral("Greeter error") : msg;
  next.failureCount = st.failureCount + 1;
  return {next, {}};
}

TransitionResult cancel(const AuthState& st) {
  AuthState next = resetToIdle(st);
  next.errorMessage = st.errorMessage;
  if (st.sessionActive) {
    return {next, AuthAction{AuthActionType::CancelSession, {}, {}}};
  }
  return {next, {}};
}

} // namespace lerp::greeter
