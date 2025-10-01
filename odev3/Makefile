CC = gcc
CFLAGS = -g
TARGET = mini_fs
SRC = main.c

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(SRC) $(CFLAGS) -o $(TARGET)

run: $(TARGET)
	@./$(TARGET)

check: $(TARGET)
	@./tests/run.sh > tests/run_log.txt 2>&1
	@diff -uw tests/expected_output.txt tests/run_log.txt || echo "Output mismatch!!!!!!!"
	echo "Check completed"

	
clean:
	rm -f $(TARGET) tests/run_log.txt disk.img
