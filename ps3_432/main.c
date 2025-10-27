#include <Windows.h>
#include <shlwapi.h>

VOID WINAPI Exit(VOID);

/* remove dependency on C std */
#ifndef USE_STD
#include <stdarg.h>

static PHANDLE g_stdout = NULL;
static PHANDLE g_stderr = NULL;

VOID WINAPI InitializeHelpers(VOID) {
    if (g_stdout == NULL)
        g_stdout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (g_stderr == NULL)
        g_stderr = GetStdHandle(STD_ERROR_HANDLE);
}

void __stdcall printf(const char * format, ...) {
    DWORD dwConsoleMode;
    DWORD dwError;
    BOOL bConsole = TRUE;
    BOOL bWriteResult;
    CHAR buf[1024];
    va_list args;

    va_start(args, format);
    wvsprintfA(buf, format, args);
    va_end(args);

    if (!GetConsoleMode(g_stdout, &dwConsoleMode))
        if ((dwError = GetLastError()) == ERROR_INVALID_HANDLE)
            bConsole = FALSE;
        else
            ExitProcess((UINT) dwError);

    if (bConsole)
        bWriteResult = WriteConsoleA(g_stdout, buf, lstrlenA(buf), NULL, NULL);
    else
        bWriteResult = WriteFile(g_stdout, buf, lstrlenA(buf), NULL, NULL);

    if (!bWriteResult)
        Exit();
}

#else
#include <stdio.h>
#endif /* USE_STD */

/* constraint 1: exclude r/w */
static HANDLE g_rwMutex = NULL;

/* constraint 2: never more than three */
static HANDLE g_semReaders = NULL;
static HANDLE g_semWriters = NULL;

/* constraint 3: fairness */
static HANDLE g_readMutex = NULL;
static HANDLE g_writeMutex = NULL;
static HANDLE g_semTurnstileReaders = NULL;
static HANDLE g_semTurnstileWriters = NULL;
static LONG g_countReaders = 0;
static LONG g_countWriters = 0;

/* additional logic to prevent deadlock when readers and writers are non-symmetric */
static LONG g_extReaders = 0;
static LONG g_extWriters = 0;

/* count number of executions */
static INT g_n, g_numReaders, g_numWriters;
static LONG g_reads = 0;
static LONG g_writes = 0;

VOID SpecialReaderExec(DWORD readerId) {
    InterlockedIncrement(&g_extReaders);
    WaitForSingleObject(g_semTurnstileReaders, INFINITE);
    WaitForSingleObject(g_semReaders, INFINITE);
    WaitForSingleObject(g_readMutex, INFINITE);
    g_countReaders++;
#ifdef DEBUG
    printf("[DEBUG] SpecialReader::Crit g_countReaders=%d.\n", g_countReaders);
#endif
    if (g_countReaders == 1) {
        WaitForSingleObject(g_rwMutex, INFINITE);
#ifdef DEBUG
        printf("[DEBUG] SpecialReader::RWLock Acquire.\n");
#endif
    }
    ReleaseMutex(g_readMutex);
    /* execute a reader */
    printf("[EXEC] SpecialReader::Execute with id %u.\n", readerId);
    InterlockedIncrement(&g_reads);
    WaitForSingleObject(g_readMutex, INFINITE);
    g_countReaders--;
    ReleaseSemaphore(g_semReaders, 1, NULL);
    if (g_countReaders == 0) {
        ReleaseSemaphore(g_rwMutex, 1, NULL);
#ifdef DEBUG
        printf("[DEBUG] SpecialReader::RWLock Release.\n");
#endif
        if (g_extWriters > 0)
            ReleaseSemaphore(g_semTurnstileWriters, g_numWriters, NULL);
        else
            ReleaseSemaphore(g_semTurnstileReaders, g_numReaders, NULL);
    }
    ReleaseMutex(g_readMutex);
    InterlockedDecrement(&g_extReaders);
}

DWORD WINAPI SpecialReaderFunc(LPVOID param) {
    DWORD readerId = (DWORD)param;
    LONG i;

    printf("[INFO] SpecialReader::Enter with id %u.\n", readerId);

    for (i = 0; i < g_n; ++i)
        SpecialReaderExec(readerId);

    printf("[INFO] SpecialReader:: Exit with id %u.\n", readerId);
    return 0;
}

VOID SpecialWriterExec(DWORD writerId) {
    InterlockedIncrement(&g_extWriters);
    WaitForSingleObject(g_semTurnstileWriters, INFINITE);
    WaitForSingleObject(g_semWriters, INFINITE);
    WaitForSingleObject(g_writeMutex, INFINITE);
    g_countWriters++;
#ifdef DEBUG
    printf("[DEBUG] SpecialWriter::Crit g_countWriters=%d.\n", g_countWriters);
#endif
    if (g_countWriters == 1) {
        WaitForSingleObject(g_rwMutex, INFINITE);
#ifdef DEBUG
        printf("[DEBUG] SpecialWriter::RWLock Acquire.\n");
#endif
    }
    ReleaseMutex(g_writeMutex);
    /* execute a reader */
    printf("[EXEC] SpecialWriter::Execute with id %u.\n", writerId);
    InterlockedIncrement(&g_writes);
    WaitForSingleObject(g_writeMutex, INFINITE);
    g_countWriters--;
    ReleaseSemaphore(g_semWriters, 1, NULL);
    if (g_countWriters == 0) {
        ReleaseSemaphore(g_rwMutex, 1, NULL);
#ifdef DEBUG
        printf("[DEBUG] SpecialWriter::RWLock Release.\n");
#endif
        if (g_extReaders > 0)
            ReleaseSemaphore(g_semTurnstileReaders, g_numReaders, NULL);
        else
            ReleaseSemaphore(g_semTurnstileWriters, g_numWriters, NULL);
    }
    ReleaseMutex(g_writeMutex);
    InterlockedDecrement(&g_extWriters);
}

DWORD WINAPI SpecialWriterFunc(LPVOID param) {
    DWORD writerId = (DWORD) param;
    LONG i;

    printf("[INFO] SpecialWriter::Enter with id %u.\n", writerId);

    for (i = 0; i < g_n; ++i)
        SpecialWriterExec(writerId);

    printf("[INFO] SpecialWriter:: Exit with id %u.\n", writerId);
    return 0;
}

int __cdecl main() {
    LPWSTR *szArglist;
    LPSTR szArg;
    INT nArgs;
    INT bufSize;

    INT i;

    HANDLE *hReaders, *hWriters;

    szArglist = CommandLineToArgvW(GetCommandLineW(), &nArgs);
    if (szArglist == NULL)
        Exit();

    InitializeHelpers();

    if (nArgs != 4) {
        bufSize = WideCharToMultiByte(CP_ACP, 0, szArglist[0], -1, NULL, 0, NULL, NULL);
        szArg = (LPSTR) LocalAlloc(LMEM_FIXED, (SIZE_T) bufSize);
        if (szArg == NULL)
            Exit();
        i = WideCharToMultiByte(CP_ACP, 0, szArglist[0], -1, szArg, bufSize, NULL, NULL);
        if (!i)
            Exit();
        printf("Usage: %s <number of readers> <number of writers> <n>", szArg);
        LocalFree(szArg);
        return 0;
    }

    g_numReaders = StrToIntW(szArglist[1]);
    g_numWriters = StrToIntW(szArglist[2]);
    g_n = StrToIntW(szArglist[3]);
    LocalFree(szArglist);

    hReaders = (HANDLE*) LocalAlloc(LMEM_FIXED, sizeof(HANDLE) * g_numReaders);
    hWriters = (HANDLE*) LocalAlloc(LMEM_FIXED, sizeof(HANDLE) * g_numWriters);

    g_rwMutex = CreateSemaphoreA(NULL, 1, 1, NULL);
    g_readMutex = CreateMutexA(NULL, FALSE, NULL);
    g_writeMutex = CreateMutexA(NULL, FALSE, NULL);
    g_semReaders = CreateSemaphoreA(NULL, 3, 3, NULL);
    g_semWriters = CreateSemaphoreA(NULL, 3, 3, NULL);
    g_semTurnstileReaders = CreateSemaphoreA(NULL, g_numReaders, g_numReaders, NULL);
    g_semTurnstileWriters = CreateSemaphoreA(NULL, g_numReaders > 0 ? 0 : g_numWriters, g_numWriters, NULL);

    for (i = 0; i < g_numReaders; i++)
        hReaders[i] = CreateThread(NULL,
            0,
            (LPTHREAD_START_ROUTINE) SpecialReaderFunc, 
            (LPVOID) i,
            0,
            NULL);

    for (i = 0; i < g_numWriters; i++)
        hWriters[i] = CreateThread(NULL,
        0,
        (LPTHREAD_START_ROUTINE) SpecialWriterFunc, 
        (LPVOID) i,
        0,
        NULL);

    WaitForMultipleObjects(g_numReaders, hReaders, TRUE, INFINITE);
    WaitForMultipleObjects(g_numWriters, hWriters, TRUE, INFINITE);

    printf("[INFO] Completed %ld reads and %ld writes, for a total of %ld\n", g_reads, g_writes, g_reads + g_writes);

    CloseHandle(g_rwMutex);
    CloseHandle(g_readMutex);
    CloseHandle(g_writeMutex);
    CloseHandle(g_semReaders);
    CloseHandle(g_semWriters);
    CloseHandle(g_semTurnstileReaders);
    CloseHandle(g_semTurnstileWriters);

    for (i = 0; i < g_numReaders; i++)
        CloseHandle(hReaders[i]);
    for (i = 0; i < g_numWriters; i++)
        CloseHandle(hWriters[i]);

    LocalFree(hReaders);
    LocalFree(hWriters);
    return 0;
}

VOID WINAPI Exit(VOID) {
    ExitProcess((UINT) GetLastError());
}
