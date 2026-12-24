#!/system/bin/sh
SKIPUNZIP=0
ui_print "- AutoUnLoop PerApp 安装"
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm "$MODPATH/service.sh" 0 0 0755
set_perm "$MODPATH/config.conf" 0 0 0644
