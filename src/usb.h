#ifndef USB_H
#define USB_H

int usb_init(void);
int usb_send_line(const char *line);
int usb_receive_all(void);
int usb_command(const char *cmd);

#endif