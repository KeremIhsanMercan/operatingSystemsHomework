#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <time.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

///////////////////////////// ASSUMPTIONS /////////////////////////////
#define MAX_NUMBER_OF_PRODUCTS 100
#define MAX_NUMBER_OF_REQUESTS 100
#define TIMEOUT_FOR_PAYMENT_SECOND 5   // change these two values to test timout scenarios
#define TIME_INTERVAL_BETWEEN_ARRIVAL_OF_GROUPS_SECOND 10
#define MAX_LENGTH_OF_LOG_MESSAGE 1024
#define RANDOM_ENABLE 1 // set to 0 to disable random decision of not purchasing
///////////////////////////////////////////////////////////////////////

///////////////////////////// GLOBAL VARIABLES /////////////////////////////
int num_customers = 0;
int num_products = 0;
int reservation_timeout_ms = 0;
int max_concurrent_payments = 0;
int stocks[MAX_NUMBER_OF_PRODUCTS] = {0};
////////////////////////////////////////////////////////////////////////////

///////////////////////////// LOCKS AND CONDITION VARIABLES /////////////////////////////
pthread_mutex_t stock_mutexes[MAX_NUMBER_OF_PRODUCTS]; // mutex for each product
pthread_mutex_t payment_mutex;      // mutex for cashier
pthread_cond_t payment_cond;        // condition variable for cashier
int current_payments = 0;           // current number of payments (max value is max_concurrent_payments)
pthread_cond_t product_conds[MAX_NUMBER_OF_PRODUCTS]; // condition variable for each product which will signal to retry logic
pthread_mutex_t print_mutex; // mutex for printing to avoid mixed log messages
/////////////////////////////////////////////////////////////////////////////////////////

typedef struct {
    int customer_id;
    int product_id;
    int quantity;
} ProductRequest;

void add_time(char* str, size_t bufsize) {
    char timebuf[32];
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    strftime(timebuf, sizeof(timebuf), "[%H:%M:%S] ", &tm_now);

    size_t len = strlen(str);
    size_t time_len = strlen(timebuf);
    if (len + time_len >= bufsize) {
        fprintf(stderr, "Buffer overflow, incredibly long string for log\n");
        return;
    }

    memmove(str + time_len, str, len + 1);
    memcpy(str, timebuf, time_len);
}

// to print logs as a single string
void print_stock_to_buffer(char* buffer, size_t bufsize) {
    int offset = 0;
    offset += snprintf(buffer + offset, bufsize - offset, "Stock: [");
    for (int i = 0; i < num_products; i++) {
        offset += snprintf(buffer + offset, bufsize - offset, "product %d: %d", i, stocks[i]);
        if (i < num_products - 1) {
            offset += snprintf(buffer + offset, bufsize - offset, ", ");
        } else {
            offset += snprintf(buffer + offset, bufsize - offset, "]");
        }
    }
}

// print logs into log.txt file
void log_to_file(const char* str) {
    FILE* logf = fopen("log.txt", "a"); // opens in append mode (file must be empty before the run)
    if (logf) {
        fputs(str, logf);
        fclose(logf);
    }
}

// thread function for requests
void* thread_for_request(void* arg) {

    ProductRequest* request = (ProductRequest*)arg;
    
    int customer_id = request->customer_id;
    int product_id = request->product_id;
    int quantity = request->quantity;
    char buffer[MAX_LENGTH_OF_LOG_MESSAGE];
    int offset = 0;
    if (product_id < 0 || product_id >= num_products || quantity < 0 || customer_id < 0 || customer_id > num_customers) {
        pthread_mutex_lock(&print_mutex);
        snprintf(buffer, sizeof(buffer), "Invalid request from customer %d for product %d with quantity %d\n", customer_id, product_id, quantity);
        add_time(buffer, sizeof(buffer));
        printf("%s", buffer);
        log_to_file(buffer);
        pthread_mutex_unlock(&print_mutex);
        return NULL;
    }
    
    pthread_mutex_lock(&stock_mutexes[product_id]);
    if (stocks[product_id] >= quantity) {
        stocks[product_id] -= quantity;

        pthread_mutex_lock(&print_mutex);
        offset = 0;
        offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d tried to add product %d (qty %d) to cart | ", customer_id, product_id, quantity);
        print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
        strncat(buffer, "\t// succeed\n", sizeof(buffer) - strlen(buffer) - 1);
        add_time(buffer, sizeof(buffer));
        printf("%s", buffer);
        log_to_file(buffer);
        pthread_mutex_unlock(&print_mutex);

    } else { // retry logic in case of not enough stock
        pthread_mutex_lock(&print_mutex);
        offset = 0;
        offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d tried to add product %d (qty %d) but only %d were available | ", customer_id, product_id, quantity, stocks[product_id]);
        print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
        strncat(buffer, "\t// failed\n", sizeof(buffer) - strlen(buffer) - 1);
        add_time(buffer, sizeof(buffer));
        printf("%s", buffer);
        log_to_file(buffer);
        pthread_mutex_unlock(&print_mutex);

        // simulate timeout in case of sleeping forever
        struct timespec timeout;
        clock_gettime(CLOCK_REALTIME, &timeout);
        timeout.tv_sec += reservation_timeout_ms / 1000;

        pthread_cond_timedwait(&product_conds[product_id], &stock_mutexes[product_id], &timeout);
        
        if (stocks[product_id] >= quantity) {
            stocks[product_id] -= quantity;

            pthread_mutex_lock(&print_mutex);
            offset = 0;
            offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d retried to add product %d (qty %d) to cart | ", customer_id, product_id, quantity);
            print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
            strncat(buffer, "\t// succeed\n", sizeof(buffer) - strlen(buffer) - 1);
            add_time(buffer, sizeof(buffer));
            printf("%s", buffer);
            log_to_file(buffer);
            pthread_mutex_unlock(&print_mutex);
        } else {    // finish thread if retry failed
            pthread_mutex_lock(&print_mutex);
            offset = 0;
            offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d retry attempt failed - product already reserved (or purchased) by another customer | ", customer_id);
            print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
            strncat(buffer, "\t// no more retry for this thread\n", sizeof(buffer) - strlen(buffer) - 1);
            add_time(buffer, sizeof(buffer));
            printf("%s", buffer);
            log_to_file(buffer);
            pthread_mutex_unlock(&print_mutex);

            pthread_mutex_unlock(&stock_mutexes[product_id]);
            return NULL;
        }
        
    }
    pthread_mutex_unlock(&stock_mutexes[product_id]);


    //// 50% chance to randomly decide not to purchase
    if (RANDOM_ENABLE != 1) {
        goto proceed_with_payment;
    }

    int will_purchase = rand() % 2;
    if (will_purchase == 0) {
        pthread_mutex_lock(&stock_mutexes[product_id]);
        stocks[product_id] += quantity;
        
        pthread_mutex_lock(&print_mutex);
        offset = 0;
        offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d randomly decided not to purchase product %d (qty %d). Product %d (qty %d) returned to stock! | ", customer_id, product_id, quantity, product_id, quantity);
        print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
        strncat(buffer, "\n", sizeof(buffer) - strlen(buffer) - 1);
        add_time(buffer, sizeof(buffer));
        printf("%s", buffer);
        log_to_file(buffer);
        pthread_mutex_unlock(&print_mutex);
        
        pthread_cond_broadcast(&product_conds[product_id]); // notify other threads waiting for this product to get returned to stock
        pthread_mutex_unlock(&stock_mutexes[product_id]);
        

        sleep(reservation_timeout_ms / 1000);
        
        return NULL;
    }
    //// end of random decision
    proceed_with_payment:

    // reservation timeout
    struct timespec timeout;
    clock_gettime(CLOCK_REALTIME, &timeout);
    timeout.tv_sec += reservation_timeout_ms / 1000;
    
    pthread_mutex_lock(&print_mutex);
    offset = 0;
    offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d attempted to purchase product %d (qty %d) | ", customer_id, product_id, quantity);
    print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
    strncat(buffer, "\n", sizeof(buffer) - strlen(buffer) - 1);
    add_time(buffer, sizeof(buffer));
    printf("%s", buffer);
    log_to_file(buffer);
    pthread_mutex_unlock(&print_mutex);
    
    pthread_mutex_lock(&payment_mutex);
    if (current_payments >= max_concurrent_payments) { // first waiting log message
        pthread_mutex_lock(&print_mutex);
        snprintf(buffer, sizeof(buffer), "Customer %d couldn't purchase product %d (qty %d) and had to wait! (maximum number of concurrent payments reached!)\n", customer_id, product_id, quantity);
        add_time(buffer, sizeof(buffer));
        printf("%s", buffer);
        log_to_file(buffer);
        pthread_mutex_unlock(&print_mutex);
        
    }

    while (current_payments >= max_concurrent_payments) { // testing of state variable
        int rc = pthread_cond_timedwait(&payment_cond, &payment_mutex, &timeout);
        if (rc == ETIMEDOUT) { // timeout occurred

            pthread_mutex_lock(&stock_mutexes[product_id]);
            stocks[product_id] += quantity;

            pthread_mutex_lock(&print_mutex);
            offset = 0;
            offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d could not purchase product %d (qty %d) in time. Timeout is expired!!! Product %d (qty %d) returned to stock! | ", customer_id, product_id, quantity, product_id, quantity);
            print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
            strncat(buffer, "\n", sizeof(buffer) - strlen(buffer) - 1);
            add_time(buffer, sizeof(buffer));
            printf("%s", buffer);
            log_to_file(buffer);
            pthread_mutex_unlock(&print_mutex);
            
            
            pthread_cond_broadcast(&product_conds[product_id]); // notify other threads waiting for this product to get returned to stock
            pthread_mutex_unlock(&stock_mutexes[product_id]);
            
            pthread_mutex_unlock(&payment_mutex);
            return NULL;
        }

        pthread_mutex_lock(&print_mutex); // second (out of waiting) log message
        offset = 0;
        offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d (automatically) retried to purchase product %d (qty %d) | ", customer_id, product_id, quantity);
        print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
        strncat(buffer, "\t //(checked for available cashier slot before timeout expired.)\n", sizeof(buffer) - strlen(buffer) - 1);
        add_time(buffer, sizeof(buffer));
        printf("%s", buffer);
        log_to_file(buffer);
        pthread_mutex_unlock(&print_mutex);
        
    }

    // proceed with payment
    current_payments++;
    pthread_mutex_unlock(&payment_mutex);

    sleep(TIMEOUT_FOR_PAYMENT_SECOND); // simulate payment processing time
    
    pthread_mutex_lock(&print_mutex);
    offset = 0;
    offset += snprintf(buffer + offset, sizeof(buffer) - offset, "Customer %d purchased product %d (qty %d) | ", customer_id, product_id, quantity);
    print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
    strncat(buffer, "\n", sizeof(buffer) - strlen(buffer) - 1);
    add_time(buffer, sizeof(buffer));
    printf("%s", buffer);
    log_to_file(buffer);
    pthread_mutex_unlock(&print_mutex);


    pthread_mutex_lock(&stock_mutexes[product_id]);
    pthread_cond_broadcast(&product_conds[product_id]); // notify other threads waiting for this product to get returned to stock
    pthread_mutex_unlock(&stock_mutexes[product_id]);
    

    pthread_mutex_lock(&payment_mutex);
    current_payments--;
    pthread_cond_signal(&payment_cond);
    pthread_mutex_unlock(&payment_mutex);
    return NULL;
}


int main() {

    srand(time(NULL));

    FILE *file = fopen("input.txt", "r");
    if (!file) {
        perror("input.txt");
        return 1;
    }

    fscanf(file, "num_customers=%d\n", &num_customers);
    fscanf(file, "num_products=%d\n", &num_products);
    fscanf(file, "reservation_timeout_ms=%d\n", &reservation_timeout_ms);
    fscanf(file, "max_concurrent_payments=%d\n", &max_concurrent_payments);

    char read_line[256];

    fgets(read_line, sizeof(read_line), file);
    char *stock_ptr = strchr(read_line, '=');
    if (stock_ptr) {
        stock_ptr++;   
    } else {
        stock_ptr = read_line;
    }

    for (int i = 0; i < num_products; i++) {
        sscanf(stock_ptr, "%d", &stocks[i]);
        stock_ptr = strchr(stock_ptr, ',');
        if (stock_ptr) {
            stock_ptr++;   
        } else {
            break;;
        }
    }
    
    ProductRequest requests[MAX_NUMBER_OF_REQUESTS];
    int request_count = 0;
    
    // to store how many requests are in each group (arrived at the same time)
    int group_counts[MAX_NUMBER_OF_REQUESTS] = {0}; // group_counts[i] = number of requests in group i
    int group_index = 0;
    int current_group_count = 0;
    
    while (fgets(read_line, sizeof(read_line), file)) {
        if (read_line[0] == '\n' || read_line[0] == '\r') {
            if (current_group_count > 0) {
                group_counts[group_index++] = current_group_count;
                current_group_count = 0;
            }
            continue;
        }
        int cid, pid, qty;
        if (sscanf(read_line, "%d,%d,%d", &cid, &pid, &qty) == 3) {
            requests[request_count].customer_id = cid;
            requests[request_count].product_id = pid;
            requests[request_count].quantity = qty;
            request_count++;
            current_group_count++;
        }
    }

    // add the last group if there were requests since the last empty line
    if (current_group_count > 0) {
        group_counts[group_index++] = current_group_count;
    }
    
    fclose(file);

    
    char buffer[MAX_LENGTH_OF_LOG_MESSAGE];
    int offset = 0;
    offset += snprintf(buffer + offset, sizeof(buffer) - offset, "%s", "Initial ");
    print_stock_to_buffer(buffer + offset, sizeof(buffer) - offset);
    strncat(buffer, "\n", sizeof(buffer) - strlen(buffer) - 1);
    add_time(buffer, sizeof(buffer));
    printf("%s", buffer);
    log_to_file(buffer);

    // initialize mutexes and condition variables
    for (int i = 0; i < num_products; i++) {
        pthread_mutex_init(&stock_mutexes[i], NULL);
        pthread_cond_init(&product_conds[i], NULL);
    }
    
    pthread_mutex_init(&payment_mutex, NULL);
    pthread_cond_init(&payment_cond, NULL);
    pthread_mutex_init(&print_mutex, NULL);


    // processing requests 
    pthread_t threads[request_count];
    int t = 0;
    int req_index = 0;

    ProductRequest* req = malloc(sizeof(ProductRequest) * request_count);
    if (req == NULL) {
        perror("malloc");
        return 1;
    }

    for (int g = 0; g < group_index; g++) {
        for (int j = 0; j < group_counts[g]; j++, req_index++) {
            req[req_index] = requests[req_index];
            if (pthread_create(&threads[t++], NULL, thread_for_request, &req[req_index]) != 0) {
                perror("pthread_create");
            }            
        }
        if (g == group_index - 1) { // dont sleep after last group
            break;
        }
        sleep(TIME_INTERVAL_BETWEEN_ARRIVAL_OF_GROUPS_SECOND);
    }

    // wait for all threads to finish before terminating the program
    for (int i = 0; i < t; i++) {
        pthread_join(threads[i], NULL);
    }

    free(req);
    // destroy mutexes and condition variables
    for (int i = 0; i < num_products; i++) {
        pthread_mutex_destroy(&stock_mutexes[i]);
        pthread_cond_destroy(&product_conds[i]);
    }
    pthread_mutex_destroy(&payment_mutex);
    pthread_mutex_destroy(&print_mutex);
    pthread_cond_destroy(&payment_cond);


    offset = 0;
    offset += snprintf(buffer + offset, sizeof(buffer) - offset, "All requests processed.\n");
    add_time(buffer, sizeof(buffer));
    printf("%s", buffer);
    log_to_file(buffer);

    return 0;
}