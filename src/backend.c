#include <stdio.h>
#include <string.h>

#include "usb.h"

#define CONFIG_DIR "/data/data/com.termux/files/home/.termcdc"
#define CMDFILE    CONFIG_DIR "/cmd.txt"

static int load_command(char *buf, size_t size)
{
    FILE *f = fopen(CMDFILE, "r");
    if (!f)
        return -1;

    if (!fgets(buf, size, f))
    {
        fclose(f);
        return -1;
    }

    buf[strcspn(buf, "\r\n")] = 0;

    fclose(f);
    return 0;
}

int main(void)
{
    FILE *dbg = fopen("/data/data/com.termux/files/home/.termcdc/backend.log", "a");
if (dbg)
{
    fprintf(dbg, "Backend started\n");
    fclose(dbg);
}

    printf("Backend started\n");
    char cmd[256];

    if (load_command(cmd, sizeof(cmd)) != 0)
    {
        printf("No command found.\n");
        return 1;
    }

    if (usb_init() != 0)
        return 1;

    return usb_command(cmd);
}