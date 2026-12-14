# Security Policy

## Reporting a Vulnerability

Because `thelerp/greeter` interacts with `greetd`, PAM authentication, and session launch, please report security issues privately using GitHub Security Advisories instead of opening a public issue:

- **GitHub:** *Security* -> *Advisories* -> *Report a vulnerability*

Please include:
- The commit (`git rev-parse HEAD`) or release tag, distribution, and `greetd` version.
- Minimal reproduction steps without passwords, tokens, or personal paths.
- Expected impact and any suggested fix.

For Lerp's overall trust model and recovery paths, see `SECURITY.md` in `thelerp/lerp`.
