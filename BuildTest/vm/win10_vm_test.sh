#!/usr/bin/env bash
# 在 WSL 中执行：准备或收集/恢复 Win10 虚拟机的无界面 GUI 冒烟测试。
set -euo pipefail

MNT="/mnt/sfcwin"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
EXE="$ROOT/BuildTest/bin/SFC/SimpleFilesCompressorGUI.exe"
GUEST_SCRIPT="$SCRIPT_DIR/guest_smoke.ps1"
NBD="/dev/nbd0"

die() {
    echo "ERROR: $*" >&2
    exit 1
}

require_root() {
    if [ "$(id -u)" -ne 0 ]; then
        die "需要 root 权限运行（qemu-nbd 与 ntfs-3g 挂载）"
    fi
}

cleanup_mount() {
    umount "$MNT" 2>/dev/null || true
    qemu-nbd -d "$NBD" 2>/dev/null || true
}

mount_vmdk() {
    local vmdk="$1"
    local readonly="$2"
    [ -f "$vmdk" ] || die "VMDK 不存在: $vmdk"
    [ -d "$MNT" ] || mkdir -p "$MNT"
    cleanup_mount
    sleep 2
    modprobe nbd max_part=16
    if [ "$readonly" = "1" ]; then
        qemu-nbd -r --format=vmdk --connect="$NBD" "$vmdk"
    else
        qemu-nbd --format=vmdk --connect="$NBD" "$vmdk"
    fi
    sleep 2
    if [ ! -b "${NBD}p2" ]; then
        partx -a "$NBD" >/dev/null 2>&1 || true
        sleep 1
    fi
    [ -b "${NBD}p2" ] || die "未发现分区 ${NBD}p2"
    if [ "$readonly" = "1" ]; then
        mount -t ntfs-3g -o ro "${NBD}p2" "$MNT"
    else
        mount -t ntfs-3g "${NBD}p2" "$MNT"
    fi
}

prepare_vm() {
    local vmdk="$1"
    local backup_dir="$2"
    local guest_user="${3:-YONAGI}"
    local cfg="$MNT/Windows/System32/config"

    [ -f "$EXE" ] || die "未找到 GUI 产物: $EXE，请先完成 Release 构建"
    [ -f "$GUEST_SCRIPT" ] || die "未找到 guest_smoke.ps1"
    if [ -e "$backup_dir/SAM" ] || [ -e "$backup_dir/SOFTWARE" ]; then
        die "备份目录已包含 SAM/SOFTWARE，拒绝覆盖: $backup_dir"
    fi

    mount_vmdk "$vmdk" 0
    mkdir -p "$backup_dir"
    cp "$cfg/SAM" "$backup_dir/SAM"
    cp "$cfg/SOFTWARE" "$backup_dir/SOFTWARE"
    cp "$cfg/SYSTEM" "$backup_dir/SYSTEM"

    cp "$cfg/SAM" /tmp/sfc_vm_SAM
    printf '1\nq\ny\nq\n' | chntpw -u "$guest_user" /tmp/sfc_vm_SAM >/tmp/sfc_vm_chntpw.log 2>&1 || true
    if cmp -s "$backup_dir/SAM" /tmp/sfc_vm_SAM; then
        die "chntpw 未修改 SAM，清空密码失败"
    fi
    cp /tmp/sfc_vm_SAM "$cfg/SAM"

    cp "$cfg/SOFTWARE" /tmp/sfc_vm_SOFTWARE
    python3 - "$cfg/SYSTEM" "$guest_user" <<'PY'
import sys
import hivex

system_path, guest_user = sys.argv[1], sys.argv[2]
system_hive = hivex.Hivex(system_path)
root = system_hive.root()
select_node = system_hive.node_get_child(root, "Select")
current_value = system_hive.node_get_value(select_node, "Current")
current = int.from_bytes(system_hive.value_value(current_value)[1], "little")
control_set = "ControlSet%03d" % current
computer_node = system_hive.node_get_child(root, control_set)
for part in ("Control", "ComputerName", "ComputerName"):
    computer_node = system_hive.node_get_child(computer_node, part)
name_value = system_hive.node_get_value(computer_node, "ComputerName")
computer_name = system_hive.value_value(name_value)[1].decode("utf-16-le").rstrip("\x00")
if not computer_name:
    raise SystemExit("无法从 SYSTEM 读取计算机名")

software = hivex.Hivex("/tmp/sfc_vm_SOFTWARE", write=True)
node = software.root()
for part in ("Microsoft", "Windows NT", "CurrentVersion", "Winlogon"):
    node = software.node_get_child(node, part)

def setval(key, text):
    software.node_set_value(node, {"key": key, "t": 1, "value": text.encode("utf-16-le") + b"\x00\x00"})

setval("AutoAdminLogon", "1")
setval("DefaultUserName", guest_user)
setval("DefaultPassword", "")
setval("DefaultDomainName", computer_name)
software.commit("/tmp/sfc_vm_SOFTWARE")
print("prepared auto-logon for %s\\%s" % (computer_name, guest_user))
PY
    cp /tmp/sfc_vm_SOFTWARE "$cfg/SOFTWARE"

    local dest="$MNT/Users/$guest_user/sfc_test"
    rm -rf "$dest"
    mkdir -p "$dest"
    cp "$EXE" "$dest/SimpleFilesCompressorGUI.exe"
    cp "$GUEST_SCRIPT" "$dest/guest_smoke.ps1"
    local startup="$MNT/Users/$guest_user/AppData/Roaming/Microsoft/Windows/Start Menu/Programs/Startup"
    mkdir -p "$startup"
    {
        printf '@echo off\r\n'
        printf 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "C:\\Users\\%s\\sfc_test\\guest_smoke.ps1" > "C:\\Users\\%s\\sfc_test\\run.log" 2>&1\r\n' "$guest_user" "$guest_user"
        printf 'shutdown.exe /s /t 5 /f\r\n'
    } > "$startup/sfc_vm_test.cmd"
    sync
    cleanup_mount
    echo "PREPARED vmdk=$vmdk backup=$backup_dir guest=$guest_user"
}

collect_vm() {
    local vmdk="$1"
    local backup_dir="$2"
    local out_dir="$3"
    local guest_user="${4:-YONAGI}"
    local cfg="$MNT/Windows/System32/config"

    [ -f "$backup_dir/SAM" ] || die "缺少 SAM 备份: $backup_dir/SAM"
    [ -f "$backup_dir/SOFTWARE" ] || die "缺少 SOFTWARE 备份: $backup_dir/SOFTWARE"

    mount_vmdk "$vmdk" 0
    rm -rf "$out_dir"
    mkdir -p "$out_dir"
    for name in result.txt run.log screen.png; do
        if [ -f "$MNT/Users/$guest_user/sfc_test/$name" ]; then
            cp "$MNT/Users/$guest_user/sfc_test/$name" "$out_dir/$name"
        fi
    done
    echo "=== result.txt ==="
    cat "$out_dir/result.txt" 2>/dev/null || echo "(missing result.txt)"

    cp "$backup_dir/SAM" "$cfg/SAM"
    cp "$backup_dir/SOFTWARE" "$cfg/SOFTWARE"
    cmp -s "$backup_dir/SAM" "$cfg/SAM" || die "SAM 恢复校验失败"
    cmp -s "$backup_dir/SOFTWARE" "$cfg/SOFTWARE" || die "SOFTWARE 恢复校验失败"
    rm -rf "$MNT/Users/$guest_user/sfc_test"
    rm -f "$MNT/Users/$guest_user/AppData/Roaming/Microsoft/Windows/Start Menu/Programs/Startup/sfc_vm_test.cmd"
    sync
    cleanup_mount
    echo "RESTORED backup=$backup_dir out=$out_dir"
}

require_root
if [ "$#" -lt 1 ]; then
    echo "用法: $0 prepare <vmdk> <backup-dir> [guest-user]" >&2
    echo "      $0 collect <vmdk> <backup-dir> <out-dir> [guest-user]" >&2
    exit 2
fi

case "$1" in
    prepare)
        [ "$#" -ge 3 ] || die "用法: $0 prepare <vmdk> <backup-dir> [guest-user]"
        prepare_vm "$2" "$3" "${4:-YONAGI}"
        ;;
    collect)
        [ "$#" -ge 4 ] || die "用法: $0 collect <vmdk> <backup-dir> <out-dir> [guest-user]"
        collect_vm "$2" "$3" "$4" "${5:-YONAGI}"
        ;;
    *)
        die "未知命令: $1"
        ;;
esac
