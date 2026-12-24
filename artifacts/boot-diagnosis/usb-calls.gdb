set pagination off
target remote 127.0.0.1:59625
break bootloader_console_flush_usb
continue
bt
print cdc_txpos
print/x uart_acm_dev
break bootloader_console_write_one_char_usb
continue
bt
print cdc_txpos
info registers pc a1
detach
