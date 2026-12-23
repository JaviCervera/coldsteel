#include "process_runner.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace editor
{

ProcessRunner::ProcessRunner()
    : m_running(false)
#ifdef _WIN32
      , m_process(NULL)
#else
      , m_pid(-1)
#endif
{
}

ProcessRunner::~ProcessRunner()
{
  if (m_running)
  {
#ifdef _WIN32
    if (m_process)
      CloseHandle((HANDLE)m_process);
    m_process = NULL;
#else
    m_pid = -1;
#endif
    m_running = false;
  }
}

bool ProcessRunner::running() const
{
  return m_running;
}

bool ProcessRunner::start(const char *executable, const char *directory)
{
  if (m_running || !executable || !executable[0] || !directory || !directory[0])
    return false;

#if defined(__EMSCRIPTEN__)
  (void)executable;
  (void)directory;
  return false;
#elif defined(_WIN32)
  size_t commandSize = strlen(executable) + strlen(directory) + 16;
  char *command = (char *)malloc(commandSize);
  if (!command)
    return false;
  sprintf(command, "\"%s\" run \"%s\"", executable, directory);

  STARTUPINFOA startup;
  memset(&startup, 0, sizeof(startup));
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION processInfo;
  memset(&processInfo, 0, sizeof(processInfo));
  BOOL ok = CreateProcessA(executable, command, NULL, NULL, FALSE, 0, NULL,
                           directory, &startup, &processInfo);
  free(command);
  if (!ok)
    return false;
  CloseHandle(processInfo.hThread);
  m_process = (void *)processInfo.hProcess;
  m_running = true;
  return true;
#else
  if (access(executable, X_OK) != 0)
    return false;
  pid_t pid = fork();
  if (pid < 0)
    return false;
  if (pid == 0)
  {
    if (chdir(directory) != 0)
      _exit(127);
    char *arguments[4];
    arguments[0] = const_cast<char *>(executable);
    arguments[1] = const_cast<char *>("run");
    arguments[2] = const_cast<char *>(directory);
    arguments[3] = NULL;
    execv(executable, arguments);
    _exit(127);
  }
  m_pid = (int)pid;
  m_running = true;
  return true;
#endif
}

bool ProcessRunner::poll(int &exitCode)
{
  if (!m_running)
    return false;

#if defined(__EMSCRIPTEN__)
  exitCode = -1;
  return false;
#elif defined(_WIN32)
  HANDLE process = (HANDLE)m_process;
  if (!process)
  {
    m_running = false;
    exitCode = -1;
    return true;
  }
  DWORD waitResult = WaitForSingleObject(process, 0);
  if (waitResult == WAIT_TIMEOUT)
    return false;
  DWORD code = 0;
  if (waitResult == WAIT_OBJECT_0)
    GetExitCodeProcess(process, &code);
  CloseHandle(process);
  m_process = NULL;
  m_running = false;
  exitCode = (int)code;
  return true;
#else
  int status = 0;
  pid_t result = waitpid((pid_t)m_pid, &status, WNOHANG);
  if (result == 0)
    return false;
  m_running = false;
  m_pid = -1;
  if (result < 0)
  {
    exitCode = -1;
    return true;
  }
  if (WIFEXITED(status))
    exitCode = WEXITSTATUS(status);
  else if (WIFSIGNALED(status))
    exitCode = 128 + WTERMSIG(status);
  else
    exitCode = -1;
  return true;
#endif
}

}
