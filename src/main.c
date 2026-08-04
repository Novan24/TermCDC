#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "usb.h"

#define CONFIG_DIR "/data/data/com.termux/files/home/.termcdc"
#define LOGFILE     CONFIG_DIR "/log.txt"
#define DEVICEFILE  CONFIG_DIR "/device.conf"

static int get_first_device(char *buf, size_t size)
{
    FILE *fp = popen("termux-usb -l", "r");
    if (!fp)
    {
        perror("popen");
        return -1;
    }

    char line[512];

    while (fgets(line, sizeof(line), fp))
    {
        char *start = strchr(line, '"');
        if (!start)
            continue;

        start++;

        char *end = strchr(start, '"');
        if (!end)
            continue;

        *end = '\0';

        strncpy(buf, start, size - 1);
        buf[size - 1] = '\0';

        pclose(fp);
        return 0;
    }

    pclose(fp);
    return -1;
}

static int request_permission(const char *device)
{
    char cmd[512];

    snprintf(cmd, sizeof(cmd),
             "termux-usb -r %s", device);

    int r = system(cmd);

    return r;
}

static int ensure_config_dir(void)
{
    if (mkdir(CONFIG_DIR, 0700) == 0)
    {
        printf("Created config directory.\n");
        return 0;
    }

    if (errno == EEXIST)
        return 0;

    perror("mkdir");
    return -1;
}

static int save_device_path(const char *path)
{
    FILE *f = fopen(DEVICEFILE, "w");
    if (!f)
    {
        perror("fopen");
        return -1;
    }

    fprintf(f, "%s\n", path);
    fclose(f);

    return 0;
}
static int load_device_path(char *buf, size_t size)
{
    FILE *f = fopen(DEVICEFILE, "r");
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

/*static void list_usb_devices(void)
{
    FILE *fp = popen("termux-usb -l", "r");
    if (!fp)
    {
        perror("popen");
        return;
    }

    char line[512];

    while (fgets(line, sizeof(line), fp))
    {
        printf("%s", line);
    }

    pclose(fp);
}*/

int main(int argc, char *argv[])
{
    if (ensure_config_dir() != 0)
        return 1;
    
    if (argc >= 2)
    {
        if (strcmp(argv[1], "register") == 0)
        {
            char dev[256];

            printf("Searching USB devices...\n");

            if (get_first_device(dev, sizeof(dev)) != 0)
            {
                printf("No USB device found.\n");
                return 1;
            }

            printf("Found: %s\n", dev);

            if (save_device_path(dev) != 0)
{
    printf("Failed to save device.\n");
    return 1;
}

            if (request_permission(dev) != 0)
{
    printf("Permission request failed.\n");
    return 1;
}

return 0;
        }
    }
    if (argc >= 3)
{
    if (strcmp(argv[1], "--internal") == 0)
    {
        if (usb_init() != 0)
            return 1;

        return usb_command(argv[2]);
    }
}

if (argc >= 2)
{
    char dev[256];

    if (load_device_path(dev, sizeof(dev)) != 0)
    {
        printf("No registered device.\n");
        printf("Run: termcdc register\n");
        return 1;
    }

    const char *payload = argv[1];

    char command[1024];

    snprintf(command,
             sizeof(command),
             "termux-usb -E -e \"./termcdc --internal %s\" %s",
             payload,
             dev);
printf("RUN = %s\n", command);

    return system(command);
}

    FILE *log = fopen(LOGFILE, "w");
    

    if (!log)
        return 1;

    fprintf(log, "main()\n");

    if (usb_init() != 0)
    {
        fprintf(log, "usb_init failed\n");
        fclose(log);
        return 1;
    }

    fprintf(log, "usb_init ok\n");

    char cmd[256];

    if (!fgets(cmd, sizeof(cmd), stdin))
    {
        fprintf(log, "no stdin\n");
        fclose(log);
        return 0;
    }

    cmd[strcspn(cmd, "\r\n")] = 0;

    fprintf(log, "CMD=[%s]\n", cmd);

    int r = usb_command(cmd);

    fprintf(log, "usb_command() = %d\n", r);

    fclose(log);

    return 0;
}