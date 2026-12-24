set pagination off
target remote 127.0.0.1:59650
break bootloader_console_init
continue
return
delete breakpoints
break bootloader_read_bootloader_header
continue
bt
detach
