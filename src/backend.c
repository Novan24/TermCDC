//Termcdc engine for termux Ver 1.1, By Novan24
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
    char cmd[256];
    
    FILE *f = fopen(CONFIG_DIR "/backend.log", "a");
if (f)
{
    fprintf(f, "Backend started\n");
    fclose(f);
}

    if (load_command(cmd, sizeof(cmd)) != 0)
    {
        printf("No command found.\n");
        return 1;
    }

    if (usb_init() != 0)
        return 1;

    return usb_command(cmd);
}
