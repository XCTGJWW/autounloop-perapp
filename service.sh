#!/system/bin/sh
MODDIR=${0%/*}
mkdir -p "$MODDIR/logs"
[ -f "$MODDIR/config.conf" ] || cat > "$MODDIR/config.conf" <<'EOF'
enable=1
packages=com.example.targetapp
loopdev=/dev/block/loop4
EOF
chmod 644 "$MODDIR/config.conf"
