#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <stdbool.h>
#include <time.h>

int jobsize = 100;

struct Job
{
    char name[10];
    int arrivalTime;
    int priority;
    int executionTime;
    int fileOrder;
    bool jobdone;
    pid_t pid;
};

struct Job *current_job = NULL;

void write_log_to_file(const char *log_message) {
    FILE *log_file = fopen("scheduler.log", "a");
    if (log_file == NULL) {
        perror("Error opening log file");
        return;
    }
    fprintf(log_file, "%s", log_message);
    fclose(log_file);
}

void get_timestamp(char *buffer, size_t buffer_size) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(buffer, buffer_size, "[%Y-%m-%d %H:%M:%S]", t);
}

void signal_handler(int signum) {
    if (current_job == NULL) {
        
        printf("DEBUG: current_job is NULL in signal_handler\n");
        return;
    }

    char timestamp[30];
    get_timestamp(timestamp, sizeof(timestamp));
    if (signum == SIGCONT) {
        char log_message[200];
        snprintf(log_message, sizeof(log_message), "%s [INFO] Resuming %s (PID: %d) - SIGCONT\n", timestamp, current_job->name, getpid());
        write_log_to_file(log_message);
        
        printf("%s", log_message);
    } else if (signum == SIGSTOP) {
        char log_message[200];
        snprintf(log_message, sizeof(log_message), "%s [INFO] %s ran for %d seconds. Time slice expired - Sending SIGSTOP\n", timestamp, current_job->name, getpid());
        write_log_to_file(log_message);
        
        printf("%s", log_message);
    }
}

int main() {
    FILE *file;
    char *line = NULL;
    size_t len = 0;
    ssize_t read;
    struct Job jobs[jobsize];
    int fileIterator = 0;

    int quantumTimeLength = 0;

    file = fopen("jobs.txt", "r");
    if (file == NULL) {
        perror("Error opening file");
        return 0;
    }

    while ((read = getline(&line, &len, file)) != -1) {

        char *token = strtok(line, " ");
        
        if (strcmp(token, "TimeSlice") == 0)
        {
            token = strtok(NULL, " ");
            quantumTimeLength = atoi(token);
        } else
        {
            strcpy(jobs[fileIterator].name, token);
            token = strtok(NULL, " ");
            jobs[fileIterator].arrivalTime = atoi(token);
            token = strtok(NULL, " ");
            jobs[fileIterator].priority = atoi(token) * -1; // Multiply by -1 to make bigger number higher priority
            token = strtok(NULL, " ");
            jobs[fileIterator].executionTime = atoi(token);
            jobs[fileIterator].fileOrder = fileIterator;
            jobs[fileIterator].jobdone = false;
            jobs[fileIterator].pid = -1; // Initialize PID to -1
            fileIterator++;
        }
    }
    fclose(file);
    free(line);

    int time_passed = 0;
    int availablejobs[jobsize];
    int jobselectedlast = -1;
    for (int i = 0; i < jobsize; i++)
    {
        availablejobs[i] = 0; // 0 means not available 1 means available
    }
    bool alljobsdone = false;

    while (!alljobsdone)
    {
        int availablejobscount = 0;
        for (int i = 0; i < fileIterator; i++)
        {
            if (jobs[i].arrivalTime <= time_passed && jobs[i].jobdone == false)
            {
                availablejobs[i] = 1;
                availablejobscount++;
            }
        }

        int jobtoselect = -1;
        int selectedjobpriority = -1 * jobsize; // Initialize to the smallest possible value
        for (int i = 0; i < fileIterator; i++)
        {
            if (availablejobs[i] == 1)
            {
                if (jobselectedlast == i && availablejobscount > 1)
                {
                    continue;
                }
                
                if (jobs[i].priority > selectedjobpriority)
                {
                    jobtoselect = i;
                    selectedjobpriority = jobs[i].priority;
                } else if (jobs[i].priority == selectedjobpriority)
                {
                    if (jobs[i].arrivalTime < jobs[jobtoselect].arrivalTime)
                    {
                        jobtoselect = i;
                    } else if (jobs[i].arrivalTime == jobs[jobtoselect].arrivalTime)
                    {
                        if (jobs[i].executionTime < jobs[jobtoselect].executionTime)
                        {
                            jobtoselect = i;
                        } else if (jobs[i].executionTime == jobs[jobtoselect].executionTime)
                        {
                            if (jobs[i].fileOrder < jobs[jobtoselect].fileOrder)
                            {
                                jobtoselect = i;
                            }
                        }
                        
                    }
                }
                
            }
        }

        if (jobtoselect == -1) {
            // No job to select, increment time and continue
            time_passed++;
            continue;
        }

        current_job = &jobs[jobtoselect]; // Set the global pointer to the current job

        char timestamp[30];
        get_timestamp(timestamp, sizeof(timestamp));

        if (jobs[jobtoselect].pid == -1) {
            // Fork the job for the first time
            pid_t rc = fork();
            if (rc < 0) { // fork failed; exit
                char log_message[200];
                snprintf(log_message, sizeof(log_message), "%s [ERROR] Fork failed\n", timestamp);
                write_log_to_file(log_message);
                
                printf("%s", log_message);
                exit(1);
            } else if (rc == 0) { // child (new process)
                signal(SIGCONT, signal_handler);
                signal(SIGSTOP, signal_handler);

                char log_message[200];
                snprintf(log_message, sizeof(log_message), "%s [INFO] Forking new process for %s\n", timestamp, jobs[jobtoselect].name);
                write_log_to_file(log_message);
                
                printf("%s", log_message);

                char log_message2[200];
                snprintf(log_message2, sizeof(log_message2), "%s [INFO] Executing %s (PID: %d) using exec\n", timestamp, jobs[jobtoselect].name, getpid());
                write_log_to_file(log_message2);
                
                printf("%s", log_message2);

                execlp("./job", "./job", jobs[jobtoselect].name, NULL);
                while (jobs[jobtoselect].executionTime > 0) {
                    pause();
                }
                exit(0);
            } else { // parent goes down this path (main)
                jobs[jobtoselect].pid = rc;
            }
        } else {
            // Resume the job
            kill(jobs[jobtoselect].pid, SIGCONT);
        }

        for (int i = 0; i < quantumTimeLength; i++)
        {
            sleep(1); // running for 1 second
            time_passed++;
            jobs[jobtoselect].executionTime--;
            if (jobs[jobtoselect].executionTime <= 0)
            {
                break;
            }
        }
        

        kill(jobs[jobtoselect].pid, SIGSTOP);
        get_timestamp(timestamp, sizeof(timestamp));
        if (jobs[jobtoselect].executionTime > 0) {
            char log_message[200];
            snprintf(log_message, sizeof(log_message), "%s [INFO] %s ran for %d seconds. Time slice expired - Sending SIGSTOP\n", timestamp, jobs[jobtoselect].name, quantumTimeLength);
            write_log_to_file(log_message);

            printf("%s", log_message);
        }
        
        jobselectedlast = jobtoselect;

        if (jobs[jobtoselect].executionTime <= 0)
        {
            char log_message[200];
            snprintf(log_message, sizeof(log_message), "%s [INFO] %s completed execution. Terminating (PID: %d)\n", timestamp, jobs[jobtoselect].name, jobs[jobtoselect].pid);
            write_log_to_file(log_message);

            printf("%s", log_message);

            availablejobs[jobtoselect] = 0;
            jobs[jobtoselect].jobdone = true;
            kill(jobs[jobtoselect].pid, SIGKILL); // Terminate the job
        }

        int jobsdone = 0;
        for (int i = 0; i < fileIterator; i++)
        {
            if (jobs[i].executionTime <= 0)
            {
                jobsdone++;
            }
        }
        if (jobsdone == fileIterator)
        {
            alljobsdone = true;
        }
    }

    while (wait(NULL) > 0);

    return 0;
}