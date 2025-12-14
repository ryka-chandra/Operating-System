// test/test-shell.c
#include <stdio.h>

// Provide a definition for ticks so logger.c can link
// In the real OS, ticks is updated by the scheduler.
// Here we just keep it at 0 for testing.
unsigned long long ticks = 0;

#include "../src/logger.h"
#include "../src/shell.h"

int main() {
  printf("Running shell test (NO scheduler)...\n");
  printf("Type commands. Use 'exit' to quit.\n\n");

  init_logger("test-shell-log");

  // Run the shell I/O loop once; it will return on "exit" or EOF
  shell_main(NULL);

  close_logger();

  printf("\nShell test complete. Check log/test-shell-log\n");
  return 0;
}
