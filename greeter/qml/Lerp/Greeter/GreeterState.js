.pragma library

var IDLE_FIELDS = {
    phase: "idle",
    sessionActive: false,
    promptMessage: "",
    errorMessage: "",
    infoMessage: "",
    echoResponse: false,
    queuedResponse: null
};

function createState(initialUser) {
    return Object.assign({}, IDLE_FIELDS, {
        username: initialUser ? String(initialUser).trim() : "",
        failureCount: 0
    });
}

function patch(st, changes) {
    return Object.assign({}, st, changes);
}

function selectUser(st, username) {
    var clean = username ? String(username).trim() : "";
    if (st.phase === "launching" || st.phase === "launched")
        return { state: patch(st, {}), action: null };

    var cancel = st.sessionActive && clean !== st.username;
    var next = patch(st, {
        username: clean,
        promptMessage: "",
        errorMessage: "",
        infoMessage: "",
        echoResponse: false,
        queuedResponse: null
    });
    if (cancel) {
        next.sessionActive = false;
        next.phase = "idle";
    }
    return { state: next, action: cancel ? { type: "cancelSession" } : null };
}

function beginAuth(st, username, pendingResponse) {
    var user = (username !== undefined && username !== null ? String(username) : st.username).trim();
    if (!user) {
        return {
            state: patch(st, { errorMessage: "Enter a username", failureCount: st.failureCount + 1 }),
            action: null
        };
    }
    if (st.phase === "launching" || st.phase === "launched")
        return { state: patch(st, {}), action: null };

    var queued = pendingResponse !== undefined && pendingResponse !== null ? String(pendingResponse) : null;
    return {
        state: patch(st, {
            username: user,
            phase: "authenticating",
            sessionActive: true,
            promptMessage: "",
            errorMessage: "",
            infoMessage: "",
            echoResponse: false,
            queuedResponse: queued
        }),
        action: { type: "createSession", user: user }
    };
}

function submitInput(st, input) {
    var value = input === undefined || input === null ? "" : String(input);
    if (st.phase === "idle")
        return beginAuth(st, st.username, value);
    if (st.phase === "prompting") {
        return {
            state: patch(st, {
                phase: "submitting",
                errorMessage: "",
                infoMessage: "",
                queuedResponse: null
            }),
            action: { type: "respond", response: value }
        };
    }
    return { state: patch(st, {}), action: null };
}

function onAuthMessage(st, message, isError, responseRequired, echoResponse) {
    var msg = message ? String(message).trim() : "";
    if (!responseRequired) {
        return {
            state: patch(st, isError ? { errorMessage: msg } : { infoMessage: msg }),
            action: null
        };
    }

    // Consume a password typed before createSession completed only for secret prompts.
    if (st.queuedResponse !== null && !echoResponse) {
        return {
            state: patch(st, {
                queuedResponse: null,
                phase: "submitting",
                promptMessage: msg,
                echoResponse: false,
                errorMessage: ""
            }),
            action: { type: "respond", response: st.queuedResponse }
        };
    }

    return {
        state: patch(st, {
            queuedResponse: null,
            phase: "prompting",
            promptMessage: msg,
            echoResponse: Boolean(echoResponse),
            errorMessage: isError ? msg : st.errorMessage,
            infoMessage: isError ? st.infoMessage : ""
        }),
        action: null
    };
}

function onAuthFailure(st, message) {
    var msg = message ? String(message).trim() : "";
    return {
        state: patch(st, Object.assign({}, IDLE_FIELDS, {
            errorMessage: msg || "Authentication failed",
            failureCount: st.failureCount + 1
        })),
        action: null
    };
}

function onReadyToLaunch(st) {
    return {
        state: patch(st, {
            phase: "launching",
            queuedResponse: null,
            errorMessage: "",
            infoMessage: ""
        }),
        action: { type: "launch" }
    };
}

function onLaunched(st) {
    return {
        state: patch(st, {
            phase: "launched",
            sessionActive: false,
            queuedResponse: null
        }),
        action: null
    };
}

function onError(st, message) {
    var msg = message ? String(message).trim() : "";
    return {
        state: patch(st, Object.assign({}, IDLE_FIELDS, {
            infoMessage: st.infoMessage,
            errorMessage: msg || "Greeter error",
            failureCount: st.failureCount + 1
        })),
        action: null
    };
}

function cancel(st) {
    return {
        state: patch(st, Object.assign({}, IDLE_FIELDS, { errorMessage: st.errorMessage })),
        action: st.sessionActive ? { type: "cancelSession" } : null
    };
}

function isBusy(st) {
    return st.phase === "authenticating"
        || st.phase === "submitting"
        || st.phase === "launching"
        || st.phase === "launched";
}
