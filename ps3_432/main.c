#include <Windows.h>
#include <shlwapi.h>

/* remove dependency on C std */
#ifndef USE_STD
#include <stdarg.h>

static PHANDLE g_stdout = NULL;
static PHANDLE g_stderr = NULL;

VOID WINAPI Exit(VOID);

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

static HANDLE g_rwMutex = NULL;
static HANDLE g_semActivity = NULL;
static CRITICAL_SECTION g_critRead;
static CRITICAL_SECTION g_critWrite;
static LONG g_semReaders = 0;
static LONG g_semWriters = 0;

static INT g_n;

VOID SpecialReaderExec(DWORD readerId) {
    EnterCriticalSection(&g_critRead);
    if (++g_semReaders == 1) {
        WaitForSingleObject(g_rwMutex, INFINITE);
        /* lock acquired. re-allocate space */
        while(ReleaseSemaphore(g_semActivity, 1, NULL));
    }
    LeaveCriticalSection(&g_critRead);
    WaitForSingleObject(g_semActivity, INFINITE);
    if (g_semWriters == 0)
        ReleaseSemaphore(g_semActivity, 1, NULL);
    /* execute a reader */
    printf("[EXEC] SpecialReader::Execute with id %u.\n", readerId);
    EnterCriticalSection(&g_critRead);
    if (--g_semReaders == 0)
        ReleaseSemaphore(g_rwMutex, 1, NULL);
    LeaveCriticalSection(&g_critRead);
}

DWORD WINAPI SpecialReaderFunc(LPVOID param) {
    DWORD readerId = (DWORD) param;
    INT i;

    printf("[INFO] SpecialReader::Enter with id %u.\n", readerId);

    for (i = 0; i < g_n; i++) {
        SpecialReaderExec(readerId);
    }

    printf("[INFO] SpecialReader:: Exit with id %u.\n", readerId);
    return 0;
}

VOID SpecialWriterExec(DWORD writerId) {
    EnterCriticalSection(&g_critWrite);
    if (++g_semWriters == 1) {
        WaitForSingleObject(g_rwMutex, INFINITE);
        /* lock acquired. re-allocate space */
        while(ReleaseSemaphore(g_semActivity, 1, NULL));
    }
    LeaveCriticalSection(&g_critWrite);
    WaitForSingleObject(g_semActivity, INFINITE);
    if (g_semReaders == 0)
        ReleaseSemaphore(g_semActivity, 1, NULL);
    /* execute a writer */
    printf("[EXEC] SpecialWriter::Execute with id %u.\n", writerId);
    EnterCriticalSection(&g_critWrite);
    if (--g_semWriters == 0)
        ReleaseSemaphore(g_rwMutex, 1, NULL);
    LeaveCriticalSection(&g_critWrite);
}

DWORD WINAPI SpecialWriterFunc(LPVOID param) {
    DWORD writerId = (DWORD) param;
    INT i;

    printf("[INFO] SpecialWriter::Enter with id %u.\n", writerId);

    for (i = 0; i < g_n; i++) {
        SpecialWriterExec(writerId);
    }

    printf("[INFO] SpecialWriter:: Exit with id %u.\n", writerId);
    return 0;
}

int __cdecl main() {
    LPWSTR *szArglist;
    LPSTR szArg;
    INT nArgs;
    INT bufSize;
    INT i, t;
    HANDLE *hReaders, *hWriters;
    /* problem requirements */
    INT numReaders, numWriters;

    szArglist = CommandLineToArgvW(GetCommandLineW(), &nArgs);
    if (szArglist == NULL)
        Exit();

    InitializeHelpers();

    if (nArgs != 4) {
        bufSize = WideCharToMultiByte(CP_ACP, 0, szArglist[0], -1, NULL, 0, NULL, NULL);
        szArg = (LPSTR) LocalAlloc(LMEM_FIXED, (SIZE_T) bufSize);
        if (szArg == NULL)
            Exit();
        t = WideCharToMultiByte(CP_ACP, 0, szArglist[0], -1, szArg, bufSize, NULL, NULL);
        if (t == 0)
            Exit();
        printf("Usage: %s <number of readers> <number of writers> <n>", szArg);
        LocalFree(szArg);
        return 0;
    }

    numReaders = StrToIntW(szArglist[1]);
    numWriters = StrToIntW(szArglist[2]);
    g_n = StrToIntW(szArglist[3]);

    hReaders = (HANDLE*) LocalAlloc(LMEM_FIXED, sizeof(HANDLE) * numReaders);
    hWriters = (HANDLE*) LocalAlloc(LMEM_FIXED, sizeof(HANDLE) * numWriters);

    g_rwMutex = CreateSemaphoreA(NULL, 1, 1, NULL);
    g_semActivity = CreateSemaphoreA(NULL, 3, 3, NULL);
    InitializeCriticalSection(&g_critRead);
    InitializeCriticalSection(&g_critWrite);

    for (i = 0; i < numReaders; i++)
        hReaders[i] = CreateThread(NULL,
            0,
            (LPTHREAD_START_ROUTINE) SpecialReaderFunc, 
            (LPVOID) i,
            0,
            NULL);

    for (i = 0; i < numWriters; i++)
        hWriters[i] = CreateThread(NULL,
        0,
        (LPTHREAD_START_ROUTINE) SpecialWriterFunc, 
        (LPVOID) i,
        0,
        NULL);

    for (i = 0; i < numReaders; i++) 
        WaitForSingleObject(hReaders[i], INFINITE);

    for (i = 0; i < numWriters; i++) 
        WaitForSingleObject(hWriters[i], INFINITE);

    CloseHandle(g_rwMutex);
    CloseHandle(g_semActivity);
    DeleteCriticalSection(&g_critRead);
    DeleteCriticalSection(&g_critWrite);
    LocalFree(szArglist);
    return 0;
}

VOID WINAPI Exit(VOID) {
    ExitProcess((UINT) GetLastError());
}
