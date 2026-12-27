#pragma once

#include <QString>

namespace lerp::greeter {

// Exclusive non-blocking flock guard preventing duplicate lerp-lock instances.
// The kernel automatically releases the lock on process exit or crash.
class InstanceLock final {
public:
  InstanceLock() = default;
  ~InstanceLock();

  InstanceLock(const InstanceLock&) = delete;
  InstanceLock& operator=(const InstanceLock&) = delete;

  [[nodiscard]] static QString defaultLockPath();

  // Attempts to acquire the exclusive lock at `path` (or defaultLockPath() if empty).
  // Returns true on acquisition, false if another instance holds the lock or open fails.
  bool acquire(const QString& path = {});
  void release() noexcept;

  [[nodiscard]] bool isHeld() const noexcept { return m_fd >= 0; }
  [[nodiscard]] const QString& path() const noexcept { return m_path; }

private:
  int m_fd = -1;
  QString m_path;
};

} // namespace lerp::greeter
