This code is a Windows API implementation of the Special Readers/Writers Problem described. 

The code uses a R/W mutex to prevent readers and writers from operating simultaneously. It uses a semaphore for readers and another for writers to ensure that never more than three execute at the same time. Finally, to guarantee fairness, we switch between readers and writers for every round of readers or writers based on the number of threads of each (if there are no pending readers, we continue reading. if there are no pending writers, we continue writing)

We also use atomic variables to count the number of executions for reads and writes and report them to the user.

The special execution functions for readers and writers are symmetric. The logic revolves around the following, described below for the reader:
    * Increment an atomic variable g_extReaders. This is used to check if at least one writer is waiting for execution later.
    * Wait for the g_semTurnstileReaders semaphore, which is used to only allow one round of readers to execute at a time (by round, we mean number of threads).
    * Wait for the g_semReaders semaphore, which is used to restrict to three concurrent special readers.
    * Aquire the mutex. Within this critical section, increment the number of special readers. If it's found to be one, then we must obtain the r/w mutex from the writers, so we block. Other executors of the same type will block on the mutex.
    * Finally, after aquiring the r/w mutex, we can proceed with the execution. A maximum of three threads can execute before the semaphore g_semReaders is nonsignaled.
    * We atomically increment the reader counter, and print a statement.
    * We attempt to decrement the count of readers by aquiring the mutex protecting its critical section. If the count reaches zero, then we must release the r/w lock for the writers; but also, we must use the turnstile semaphore to allow at most g_numWriters at a time to execute before readers are executed again (to prevent deadlock, if there are no writers, we continue with the readers).
    * We release the mutex used to protect the count of readers, and decrement g_extReaders.
    
The main thread simply creates the desired number of threads and dispatches them. Each thread function executes a read/write operation depending on the executor type exactly n times.