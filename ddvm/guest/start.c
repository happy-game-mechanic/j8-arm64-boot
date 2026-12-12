#include "runtime.h"
static const char greeting[] = "DroidDiag ARM32 guest: hello from DDVM\n";
void _start(void) {
    (void)ddvm_write(1u, greeting, (uint32_t)(sizeof(greeting) - 1u));
    ddvm_exit(19u);
}
