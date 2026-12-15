#include "runtime.h"

void _start(void) {
    static const char message[] = "DroidDiag executable RAM: PASS\n";
    (void)ddvm_write(1u, message, (uint32_t)(sizeof(message) - 1u));
    ddvm_return();
}
