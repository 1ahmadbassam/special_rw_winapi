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

/* constraint 1: exclude r/w */
static HANDLE g_rwMutex = NULL;

/* constraint 2: never more than three */
static HANDLE g_semReaders = NULL;
static HANDLE g_semWriters = NULL;

/* constraint 3: fairness */
static HANDLE g_readMutex = NULL;
static HANDLE g_writeMutex = NULL;
static LONG g_countReaders = 0;
static LONG g_countWriters = 0;

/* additional logic to prevent deadlock when readers and writers are non-symmetric */
static LONG g_extReaders = 0;
static LONG g_extWriters = 0;

/* count number of executions */
static INT g_n;
static LONG g_counter = 0;
static LONG g_reads = 0;
static LONG g_writes = 0;

VOID SpecialReaderExec(DWORD readerId) {
    InterlockedIncrement(&g_extReaders);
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
    if (g_extWriters > 0)
        ReleaseSemaphore(g_semWriters, 1, NULL);
    else
        ReleaseSemaphore(g_semReaders, 1, NULL);
    if (g_countReaders == 0) {
        ReleaseSemaphore(g_rwMutex, 1, NULL);
#ifdef DEBUG
        printf("[DEBUG] SpecialReader::RWLock Release.\n");
#endif
    }
    ReleaseMutex(g_readMutex);
    InterlockedDecrement(&g_extReaders);
}

DWORD WINAPI SpecialReaderFunc(LPVOID param) {
    DWORD readerId = (DWORD) param;
    LONG i;

    printf("[INFO] SpecialReader::Enter with id %u.\n", readerId);

    while (TRUE) {
        i = InterlockedIncrement(&g_counter);
        if (i > g_n) {
            InterlockedDecrement(&g_counter);
            break; 
        }
        SpecialReaderExec(readerId);
    }

    printf("[INFO] SpecialReader:: Exit with id %u.\n", readerId);
    return 0;
}

VOID SpecialWriterExec(DWORD writerId) {
    InterlockedIncrement(&g_extWriters);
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
    if (g_extReaders > 0)
        ReleaseSemaphore(g_semReaders, 1, NULL);
    else
        ReleaseSemaphore(g_semWriters, 1, NULL);
    if (g_countWriters == 0) {
        ReleaseSemaphore(g_rwMutex, 1, NULL);
#ifdef DEBUG
        printf("[DEBUG] SpecialWriter::RWLock Release.\n");
#endif
    }
    ReleaseMutex(g_writeMutex);
    InterlockedDecrement(&g_extWriters);
}

DWORD WINAPI SpecialWriterFunc(LPVOID param) {
    DWORD writerId = (DWORD) param;
    LONG i;

    printf("[INFO] SpecialWriter::Enter with id %u.\n", writerId);

    while (TRUE) {
        i = InterlockedIncrement(&g_counter);
        if (i > g_n) {
            InterlockedDecrement(&g_counter);
            break; 
        }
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

    INT i;

    HANDLE *hReaders, *hWriters;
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
        i = WideCharToMultiByte(CP_ACP, 0, szArglist[0], -1, szArg, bufSize, NULL, NULL);
        if (!i)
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
    g_readMutex = CreateMutex(NULL, FALSE, NULL);
    g_writeMutex = CreateMutex(NULL, FALSE, NULL);
    g_semReaders = CreateSemaphoreA(NULL, 2, 3, NULL);
    g_semWriters = CreateSemaphoreA(NULL, 1, 3, NULL);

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

    printf("[INFO] Completed %ld reads and %ld writes, for a total of %ld\n", g_reads, g_writes, g_counter);

    CloseHandle(g_rwMutex);
    CloseHandle(g_readMutex);
    CloseHandle(g_writeMutex);
    CloseHandle(g_semReaders);
    CloseHandle(g_semWriters);
    LocalFree(szArglist);
    return 0;
}

VOID WINAPI Exit(VOID) {
    ExitProcess((UINT) GetLastError());
}
