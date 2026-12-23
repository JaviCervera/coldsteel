#pragma once

namespace editor
{

class ProcessRunner
{
public:
  ProcessRunner();
  ~ProcessRunner();

  bool running() const;
  bool start(const char *executable, const char *directory);
  bool poll(int &exitCode);

private:
  bool m_running;
#if defined(_WIN32)
  void *m_process;
#else
  int m_pid;
#endif

  ProcessRunner(const ProcessRunner &);
  ProcessRunner &operator=(const ProcessRunner &);
};

}
