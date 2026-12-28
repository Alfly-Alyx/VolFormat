/*
 * optimizer.c: stands in for the program of a driver in the tests of
 * defrag.com. It prints its command line and returns OPTIMIZER_EXIT.
 *
 *   optimizer break command    runs the command and sends Ctrl+Break to it
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static BOOL WINAPI OnControl(DWORD Type)
{
    (void)Type;
    /* later than the program that waits for this one would end */
    Sleep(1000);
    printf("stopped\n");
    fflush(stdout);
    ExitProcess(7);
}

static int Break(char *Command)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    DWORD ExitCode = 99;

    SetEnvironmentVariableA("OPTIMIZER_WAIT", "1");
    if (!CreateProcessA(NULL, Command, NULL, NULL, TRUE,
                        CREATE_NEW_PROCESS_GROUP, NULL, NULL, &Startup,
                        &Process)) {
        return 98;
    }
    Sleep(3000);
    GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, Process.dwProcessId);
    if (WaitForSingleObject(Process.hProcess, 20000) == WAIT_OBJECT_0) {
        GetExitCodeProcess(Process.hProcess, &ExitCode);
    }
    return (int)ExitCode;
}

int main(int argc, char **argv)
{
    char *Text = GetCommandLineA(), Input[100] = "", Line[4096];

    if (argc > 2 && strcmp(argv[1], "break") == 0) {
        return Break(strstr(Text, " break ") + 7);
    }
    if (getenv("OPTIMIZER_INPUT")) {
        fgets(Input, sizeof(Input), stdin);
    }
    WideCharToMultiByte(CP_UTF8, 0, GetCommandLineW(), -1, Line, sizeof(Line),
                        NULL, NULL);
    printf("OPTIMIZER [%s] %s\n", Line, Input);
    fflush(stdout);
    fprintf(stderr, "to stderr\n");
    if (getenv("OPTIMIZER_WAIT")) {
        SetConsoleCtrlHandler(OnControl, TRUE);
        Sleep(15000);
    }
    return getenv("OPTIMIZER_EXIT") ?
           (int)strtoul(getenv("OPTIMIZER_EXIT"), NULL, 0) : 0;
}
