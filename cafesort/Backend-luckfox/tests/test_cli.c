#define main cafesort_cli_main
#include "../src/main.c"
#undef main

#include <stdio.h>

int main(void)
{
    char *bad_port[] = { "cafesort", "serve", "--port", "0", NULL };
    char *bad_port2[] = { "cafesort", "serve", "--model", "m", "--port", "70000", NULL };
    char *bad_frames[] = { "cafesort", "serve", "--model", "m", "--frames", "-1", NULL };
    char *unknown[] = { "cafesort", "serve", "--model", "m", "--bogus", NULL };

    if (cafesort_cli_main(4, bad_port) != 2 ||
        cafesort_cli_main(6, bad_port2) != 2 ||
        cafesort_cli_main(6, bad_frames) != 2 ||
        cafesort_cli_main(5, unknown) != 2) {
        fprintf(stderr, "test_cli: argumentos invalidos no devolvieron 2\n");
        return 1;
    }
    printf("test_cli: OK (puerto/frames/argumento invalidos -> 2)\n");
    return 0;
}
