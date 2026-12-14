## Summary
<!-- Briefly describe what changed and why. Link related issues: Fixes #123 -->

## Type of change
- [ ] Bug fix
- [ ] Feature
- [ ] Schema / config migration
- [ ] Translation (i18n)
- [ ] Refactor / performance

## Verification
- [ ] Ran `sh settings-core/build.sh --test` (if touching C++ / `SettingsCore`)
- [ ] Verified sibling `mac` tests against this checkout (`LERP_CORE_DIR=../core sh tests/run.sh`)
- [ ] Confirmed backwards compatibility for existing `~/.config/lerp/config.json` files
- [ ] No hardcoded paths or machine-specific state

## AI assistance
- [ ] This PR was written or assisted by an AI tool (all changes were reviewed and tested locally)
