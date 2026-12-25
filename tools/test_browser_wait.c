// cc -O1 -I plugin tools/test_browser_wait.c -o /tmp/t && /tmp/t
#include "nvmtl_browser_wait.h"
#include <stdio.h>
static int failed;
static void ok(const char *what, int good) { printf("%s %s\n", good ? "ok  " : "FAIL", what); failed += !good; }
int main(void) {
    char *gpu[] = { "Google Chrome Helper", "--type=gpu-process", "--user-data-dir=x", 0 }, *late[] = { "Electron Helper (GPU)", "--no-sandbox", "--type=gpu-process", 0 };
    char *renderer[] = { "Google Chrome Helper (Renderer)", "--type=renderer", 0 }, *app[] = { "Google Chrome", 0 }, *name[] = { "--type=gpu-process", 0 }, *longer[] = { "x", "--type=gpu-process-2", 0 };
    ok("a GPU helper", nvmtl_browser_wait_wanted(3, gpu, NULL, NULL) && nvmtl_browser_wait_wanted(3, late, NULL, NULL));
    ok("not a renderer, the application, a program of that name, another type", !nvmtl_browser_wait_wanted(2, renderer, NULL, NULL) && !nvmtl_browser_wait_wanted(1, app, NULL, NULL) && !nvmtl_browser_wait_wanted(1, name, NULL, NULL) && !nvmtl_browser_wait_wanted(2, longer, NULL, NULL));
    ok("a value that is set wins, 0 and 1", !nvmtl_browser_wait_wanted(3, gpu, "0", NULL) && !nvmtl_browser_wait_wanted(3, gpu, "1", NULL));
    ok("NVMTL_APP_PROFILE=0 turns it off, 1 does not", !nvmtl_browser_wait_wanted(3, gpu, NULL, "0") && nvmtl_browser_wait_wanted(3, gpu, NULL, "1"));
    ok("no arguments", !nvmtl_browser_wait_wanted(0, NULL, NULL, NULL));
    printf("%d failed\n", failed); return failed != 0;
}
