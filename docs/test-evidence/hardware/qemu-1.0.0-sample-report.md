# XYLDARA OS hardware test report

- Tool: xyldara-hw-report 1.0.0 (XYLDARA OS 1.0.0 live image)
- Collected: 2027-01-02 00:15:13 UTC
- Kernel: 7.3.11-arch1-2
- Hostname: xyldara-live
- Bundle: /tmp/xyldara-hw-kit/xyldara-hw-report-20270102-001513

## Tester notes (fill in on the machine or in docs/test-evidence/hardware/)

- Machine model (see Machine: under Hardware below):
- Booted from USB in UEFI mode with Secure Boot off: yes / no
- Login screen and desktop render without distortion: yes / no
- Lock screen (Super+L) unlocks again: yes / no
- Settings Hardware / Network / Audio / Display panes open: yes / no
- Wired network (DHCP address, ping): yes / no
- Wi-Fi scan / join (network name):
- Audio: test tone audible on speakers (--tone): yes / no; on headphones: yes / no
- Microphone: input level moves in Settings > Audio: yes / no
- Anything slow, broken, or missing:

## Hardware: xyldara-hwd --summary

```
$ xyldara-hwd --summary
XYLDARA OS hardware report
  System:  XYLDARA OS 1.0.0
  Kernel:  7.3.11-arch1-2 (x86_64)
  Machine: QEMU Standard PC (Q35 + ICH9, 2009)
  CPU:     AMD Ryzen 7 3800X 8-Core Processor x2
  Memory:  1447 MiB
  GPU:     Red Hat, Inc. Virtio 1.0 GPU [1af4:1050] (rev 01) [virtio-pci]
  Network: enp0s2 up [virtio_net] 10.0.2.15/24
  Audio:   HDA Intel [HDA-Intel]
```

## Hardware: xyldara-hwd --json

The full JSON report is saved next to this file as `hardware.json` (schema 1).

## System: identity

```
$ uname -a; echo; cat /etc/os-release; echo; for f in sys_vendor product_name product_version bios_version bios_date board_name; do printf "dmi.%s=%s\n" "$f" "$(cat /sys/class/dmi/id/$f 2>/dev/null)"; done
Linux xyldara-live 7.3.11-arch1-2 #1 SMP PREEMPT_DYNAMIC Thu, 24 Dec 2026 19:23:27 +0000 x86_64 GNU/Linux

NAME="XYLDARA OS"
PRETTY_NAME="XYLDARA OS 1.0.0"
ID=xyldara
ID_LIKE=arch
BUILD_ID=rolling
ANSI_COLOR="1;37;41"
HOME_URL="https://github.com/TTvDaggerFN/XyldaraOS-Official"
DOCUMENTATION_URL="https://github.com/TTvDaggerFN/XyldaraOS-Official/tree/main/docs"
SUPPORT_URL="https://github.com/TTvDaggerFN/XyldaraOS-Official/issues"
BUG_REPORT_URL="https://github.com/TTvDaggerFN/XyldaraOS-Official/issues"
LOGO=xyldara
VERSION_ID=1.0.0
VERSION="1.0.0 (Stable Release)"
VERSION_CODENAME=Stable

dmi.sys_vendor=QEMU
dmi.product_name=Standard PC (Q35 + ICH9, 2009)
dmi.product_version=pc-q35-8.2
dmi.bios_version=2024.02-2ubuntu0.10
dmi.bios_date=09/23/2026
dmi.board_name=
```

## Firmware: kernel messages

```
$ dmesg | grep -iE "firmware|microcode|ucode" | tail -n 30
[    0.057987] [      T0] Spectre V2 : Enabling Speculation Barrier for firmware calls
[    4.487547] [      T1] systemd[1]: Clear SysFail Entry If The Boot Is Successful skipped, unmet condition check ConditionPathExists=/sys/firmware/efi/efivars/LoaderEntrySysFail-4a67b082-0a4c-41cf-b6c7-440b29bb8c4f
[    4.487617] [      T1] systemd[1]: Clear Stale Hibernate Storage Info skipped, unmet condition check ConditionPathExists=/sys/firmware/efi/efivars/HibernateLocation-8cf2644b-4b0b-428f-9387-6d876050dc67
[ 1048.301450] [    T399] faux_driver regulatory: Direct firmware load for regulatory.db failed with error -2
```

## PCI devices (lspci -nnk)

```
$ lspci -nnk
00:00.0 Host bridge [0600]: Intel Corporation 82G33/G31/P35/P31 Express DRAM Controller [8086:29c0]
	Subsystem: Red Hat, Inc. QEMU Virtual Machine [1af4:1100]
	Kernel modules: intel_agp
00:01.0 VGA compatible controller [0300]: Red Hat, Inc. Virtio 1.0 GPU [1af4:1050] (rev 01)
	Subsystem: Red Hat, Inc. QEMU [1af4:1100]
	Kernel driver in use: virtio-pci
	Kernel modules: virtio_pci
00:02.0 Ethernet controller [0200]: Red Hat, Inc. Virtio network device [1af4:1000]
	Subsystem: Red Hat, Inc. Device [1af4:0001]
	Kernel driver in use: virtio-pci
	Kernel modules: eni_vdpa
00:03.0 Audio device [0403]: Intel Corporation 82801FB/FBM/FR/FW/FRW (ICH6 Family) High Definition Audio Controller [8086:2668] (rev 01)
	Subsystem: Red Hat, Inc. QEMU Virtual Machine [1af4:1100]
	Kernel driver in use: snd_hda_intel
	Kernel modules: snd_hda_intel
00:04.0 Input device controller [0980]: Red Hat, Inc. Virtio 1.0 input [1af4:1052] (rev 01)
	Subsystem: Red Hat, Inc. QEMU [1af4:1100]
	Kernel driver in use: virtio-pci
	Kernel modules: virtio_pci
00:05.0 Keyboard controller [0900]: Red Hat, Inc. Virtio 1.0 input [1af4:1052] (rev 01)
	Subsystem: Red Hat, Inc. QEMU [1af4:1100]
	Kernel driver in use: virtio-pci
	Kernel modules: virtio_pci
00:06.0 SCSI storage controller [0100]: Red Hat, Inc. Virtio block device [1af4:1001]
	Subsystem: Red Hat, Inc. Device [1af4:0002]
	Kernel driver in use: virtio-pci
	Kernel modules: virtio_pci
00:1f.0 ISA bridge [0601]: Intel Corporation 82801IB (ICH9) LPC Interface Controller [8086:2918] (rev 02)
	Subsystem: Red Hat, Inc. QEMU Virtual Machine [1af4:1100]
	Kernel driver in use: lpc_ich
	Kernel modules: lpc_ich
00:1f.2 SATA controller [0106]: Intel Corporation 82801IR/IO/IH (ICH9R/DO/DH) 6 port SATA Controller [AHCI mode] [8086:2922] (rev 02)
	Subsystem: Red Hat, Inc. QEMU Virtual Machine [1af4:1100]
	Kernel driver in use: ahci
	Kernel modules: ahci
00:1f.3 SMBus [0c05]: Intel Corporation 82801I (ICH9 Family) SMBus Controller [8086:2930] (rev 02)
	Subsystem: Red Hat, Inc. QEMU Virtual Machine [1af4:1100]
	Kernel driver in use: i801_smbus
	Kernel modules: i2c_i801
```

## USB devices (lsusb)

```
$ lsusb 2>&1
```

## Kernel: warning and error messages

```
$ dmesg | grep -iE "error|fail|missing|taint|denied|timeout" | tail -n 60
[    1.252399] [      T1] RAS: Correctable Errors collector initialized.
[    3.838604] [    T350] systemd-imds-generator[350]: Failed to open hwdb: No such file or directory
[    3.884872] [    T339] (generato[339]: '/usr/lib/systemd/system-generators/systemd-imds-generator' failed with exit status 1.
[    4.068948] [      T1] systemd[1]: Failed to preset all unit: Unit /etc/systemd/system/systemd-networkd-wait-online.service is masked
[    4.069008] [      T1] systemd[1]: Failed to preset all unit: Unit /etc/systemd/system/systemd-networkd.service is masked
[    4.069056] [      T1] systemd[1]: Created symlink '/etc/systemd/system/sysinit.target.wants/systemd-boot-clear-sysfail.service' → '/usr/lib/systemd/system/systemd-boot-clear-sysfail.service'.
[    4.487547] [      T1] systemd[1]: Clear SysFail Entry If The Boot Is Successful skipped, unmet condition check ConditionPathExists=/sys/firmware/efi/efivars/LoaderEntrySysFail-4a67b082-0a4c-41cf-b6c7-440b29bb8c4f
[   52.590317] [     T37] audit: type=1100 audit(1798847553.002:168): pid=629 uid=0 auid=0 ses=1 msg='op=PAM:authentication grantors=? acct="root" exe="/usr/local/bin/xyldara-lockscreen" hostname=? addr=? terminal=? res=failed'
[   54.602790] [    T629] XYLDARA_LOGIN_FAILED version=1.0.0 mode=login user=root
[   65.201641] [     T37] audit: type=1100 audit(1798847565.613:169): pid=629 uid=0 auid=0 ses=1 msg='op=PAM:authentication grantors=? acct="xyldara" exe="/usr/local/bin/xyldara-lockscreen" hostname=? addr=? terminal=? res=failed'
[   67.570621] [    T629] XYLDARA_LOGIN_FAILED version=1.0.0 mode=login user=xyldara
[  670.892240] [     T37] audit: type=1100 audit(1798848171.304:402): pid=17783 uid=0 auid=0 ses=1 msg='op=PAM:authentication grantors=? acct="root" exe="/usr/local/bin/xyldara-lockscreen" hostname=xyldara-live addr=? terminal=tty1 res=failed'
[  673.241487] [  T17783] XYLDARA_LOCK_FAILED version=1.0.0 mode=lock user=root
[ 1048.301450] [    T399] faux_driver regulatory: Direct firmware load for regulatory.db failed with error -2
[ 1048.301455] [    T399] cfg80211: failed to load regulatory.db
[ 1115.078216] [     T15] wlan0: deauthenticated from 02:00:00:00:01:00 (Reason: 15=4WAY_HANDSHAKE_TIMEOUT)
```

## Network: devices (nmcli device status)

```
$ nmcli device status
DEVICE  TYPE      STATE                   CONNECTION         
enp0s2  ethernet  connected               Wired connection 1 
lo      loopback  connected (externally)  lo                 
```

## Network: addresses and routes (ip)

```
$ ip -br addr; echo; ip route
lo               UNKNOWN        127.0.0.1/8 ::1/128 
enp0s2           UP             10.0.2.15/24 fec0::730c:3175:a307:36e7/64 fe80::5acf:d4b0:fd3f:685b/64 

default via 10.0.2.2 dev enp0s2 proto dhcp src 10.0.2.15 metric 100 
10.0.2.0/24 dev enp0s2 proto kernel scope link src 10.0.2.15 metric 100 
```

## Network: NetworkManager device details

```
$ nmcli -f GENERAL.DEVICE,GENERAL.TYPE,GENERAL.STATE,GENERAL.CONNECTION,GENERAL.HWADDR,IP4.ADDRESS,IP4.GATEWAY,IP4.DNS device show
GENERAL.DEVICE:                         enp0s2
GENERAL.TYPE:                           ethernet
GENERAL.STATE:                          100 (connected)
GENERAL.CONNECTION:                     Wired connection 1
GENERAL.HWADDR:                         52:54:00:12:34:56
IP4.ADDRESS[1]:                         10.0.2.15/24
IP4.GATEWAY:                            10.0.2.2
IP4.DNS[1]:                             10.0.2.3

GENERAL.DEVICE:                         lo
GENERAL.TYPE:                           loopback
GENERAL.STATE:                          100 (connected (externally))
GENERAL.CONNECTION:                     lo
GENERAL.HWADDR:                         00:00:00:00:00:00
IP4.ADDRESS[1]:                         127.0.0.1/8
IP4.GATEWAY:                            --
```

## Network: Wi-Fi radio and scan (nmcli)

```
$ echo "radio wifi: $(nmcli radio wifi 2>&1)"; if nmcli -t -f DEVICE,TYPE device status 2>/dev/null | grep -q ":wifi"; then timeout 20 nmcli -f SSID,SIGNAL,SECURITY device wifi list --rescan yes 2>&1; else echo "no Wi-Fi device"; fi
radio wifi: enabled
no Wi-Fi device
```

## Network: DNS and connectivity probe

```
$ echo "resolv.conf:"; cat /etc/resolv.conf 2>&1; echo; echo "resolvectl dns:"; resolvectl dns 2>&1 | head -n 12; echo; echo "getent ahostsv4 example.com:"; timeout 5 getent ahostsv4 example.com 2>&1 | head -n 3; echo; echo "ping -c 2 -W 2 1.1.1.1:"; timeout 8 ping -c 2 -W 2 1.1.1.1 2>&1; echo "ping rc=$?"
resolv.conf:
# This is /run/systemd/resolve/stub-resolv.conf managed by man:systemd-resolved(8).
# Do not edit.
#
# This file might be symlinked as /etc/resolv.conf. If you're looking at
# /etc/resolv.conf and seeing this text, you have followed the symlink.
#
# This is a dynamic resolv.conf file for connecting local clients to the
# internal DNS stub resolver of systemd-resolved. This file lists all
# configured search domains.
#
# Run "resolvectl status" to see details about the uplink DNS servers
# currently in use.
#
# Third party programs should typically not access this file directly, but only
# through the symlink at /etc/resolv.conf. To manage man:resolv.conf(5) in a
# different way, replace this symlink by a static file or a different symlink.
#
# See man:systemd-resolved.service(8) for details about the supported modes of
# operation for /etc/resolv.conf.

nameserver 127.0.0.53
options edns0 trust-ad
search .

resolvectl dns:
Global:
Link 2 (enp0s2): 10.0.2.3

getent ahostsv4 example.com:
104.20.23.154   STREAM example.com
104.20.23.154   DGRAM  
104.20.23.154   RAW    

ping -c 2 -W 2 1.1.1.1:
PING 1.1.1.1 (1.1.1.1) 56(84) bytes of data.
From 10.0.2.2 icmp_seq=1 Destination Net Unreachable
From 10.0.2.2 icmp_seq=2 Destination Net Unreachable

--- 1.1.1.1 ping statistics ---
2 packets transmitted, 0 received, +2 errors, 100% packet loss, time 1000ms

ping rc=1
```

## Network: driver firmware messages (dmesg)

```
$ dmesg | grep -iE "iwlwifi|rtl|r8169|ath[0-9]|ath10k|ath11k|mt76|brcm|bcma|firmware.*(failed|error)|NetworkManager" | tail -n 25
[   16.023695] [     T37] audit: type=1130 audit(1798847516.435:97): pid=1 uid=0 auid=4294967295 ses=4294967295 msg='unit=NetworkManager comm="systemd" exe="/usr/lib/systemd/systemd" hostname=? addr=? terminal=? res=success'
[   16.039844] [     T37] audit: type=1300 audit(1798847516.451:98): arch=c000003e syscall=321 success=yes exit=26 a0=5 a1=7ffc7be91920 a2=a8 a3=0 items=0 ppid=1 pid=508 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[  282.879924] [     T37] audit: type=1111 audit(1798847783.291:250): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=device-disconnect interface="enp0s2" ifindex=2 pid=2090 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  283.383099] [     T37] audit: type=1111 audit(1798847783.794:252): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-activate uuid=7d727434-e2ea-328a-b14d-823967f7b4c8 name=576972656420636F6E6E656374696F6E2031 pid=2135 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  283.384423] [     T37] audit: type=1300 audit(1798847783.795:253): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffc7be91920 a2=a8 a3=0 items=0 ppid=1 pid=508 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[  283.550503] [     T37] audit: type=1300 audit(1798847783.962:254): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffc7be91920 a2=a8 a3=0 items=0 ppid=1 pid=508 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[  285.536812] [     T37] audit: type=1111 audit(1798847785.948:256): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=radio-control arg="wireless-enabled:off" pid=2216 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  286.147556] [     T37] audit: type=1111 audit(1798847786.559:257): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=radio-control arg="wireless-enabled:on" pid=2261 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  299.636193] [     T37] audit: type=1111 audit(1798847800.048:264): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=device-disconnect interface="enp0s2" ifindex=2 pid=2412 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  303.822606] [     T37] audit: type=1111 audit(1798847804.234:266): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-activate uuid=7d727434-e2ea-328a-b14d-823967f7b4c8 name=576972656420636F6E6E656374696F6E2031 pid=2485 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  303.826191] [     T37] audit: type=1300 audit(1798847804.238:267): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffc7be91920 a2=a8 a3=0 items=0 ppid=1 pid=508 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[  303.978102] [     T37] audit: type=1300 audit(1798847804.389:268): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffc7be91920 a2=a8 a3=0 items=0 ppid=1 pid=508 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[  308.202750] [     T37] audit: type=1111 audit(1798847808.614:269): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=radio-control arg="wireless-enabled:off" pid=2560 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  312.569339] [     T37] audit: type=1111 audit(1798847812.981:270): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=radio-control arg="wireless-enabled:on" pid=2633 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[ 1048.301450] [    T399] faux_driver regulatory: Direct firmware load for regulatory.db failed with error -2
[ 1048.573717] [     T37] audit: type=1111 audit(1798848548.985:426): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=device-managed interface="wlan1" ifindex=4 pid=18271 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[ 1107.344030] [     T37] audit: type=1111 audit(1798848607.756:437): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-add-activate uuid=c444fac0-80fb-4ad7-abf1-3eea9e1cfb7c name="Xyldara-Lab" pid=19157 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[ 1137.826496] [     T37] audit: type=1111 audit(1798848638.238:438): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-update uuid=c444fac0-80fb-4ad7-abf1-3eea9e1cfb7c name="Xyldara-Lab" args=802-11-wireless-security.psk pid=19389 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[ 1137.828532] [     T37] audit: type=1111 audit(1798848638.240:439): pid=508 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-activate uuid=c444fac0-80fb-4ad7-abf1-3eea9e1cfb7c name="Xyldara-Lab" pid=19389 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[ 1144.574479] [     T37] audit: type=1300 audit(1798848644.986:440): arch=c000003e syscall=321 success=yes exit=36 a0=5 a1=7ffc7be91920 a2=a8 a3=0 items=0 ppid=1 pid=508 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[ 1144.727564] [     T37] audit: type=1300 audit(1798848645.139:441): arch=c000003e syscall=321 success=yes exit=36 a0=5 a1=7ffc7be91920 a2=a8 a3=0 items=0 ppid=1 pid=508 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
```

## Audio: ALSA cards and devices

```
$ cat /proc/asound/cards 2>&1; echo; echo "/dev/snd:"; ls -l /dev/snd 2>&1; echo; echo "/proc/asound/modules:"; cat /proc/asound/modules 2>&1
 0 [Intel          ]: HDA-Intel - HDA Intel
                      HDA Intel at 0x80880000 irq 35

/dev/snd:
total 0
drwxr-xr-x 2 root root       60 Jan  1 23:51 by-path
crw-rw---- 1 root audio 116,  5 Jan  1 23:51 controlC0
crw-rw---- 1 root audio 116,  4 Jan  1 23:51 hwC0D0
crw-rw---- 1 root audio 116,  3 Jan  1 23:56 pcmC0D0c
crw-rw---- 1 root audio 116,  2 Jan  2 00:11 pcmC0D0p
crw-rw---- 1 root audio 116,  1 Jan  1 23:53 seq
crw-rw---- 1 root audio 116, 33 Jan  1 23:51 timer

/proc/asound/modules:
 0 snd_hda_intel
```

## Audio: kernel messages (dmesg)

```
$ dmesg | grep -iE "snd|hda|sof-audio|sound|audio" | tail -n 25
[    9.798687] [    T473] snd_hda_codec_generic hdaudioC0D0: autoconfig for Generic: line_outs=1 (0x3/0x0/0x0/0x0/0x0) type:line
[    9.798693] [    T473] snd_hda_codec_generic hdaudioC0D0:    speaker_outs=0 (0x0/0x0/0x0/0x0/0x0)
[    9.798695] [    T473] snd_hda_codec_generic hdaudioC0D0:    hp_outs=0 (0x0/0x0/0x0/0x0/0x0)
[    9.798697] [    T473] snd_hda_codec_generic hdaudioC0D0:    mono: mono_out=0x0
[    9.798698] [    T473] snd_hda_codec_generic hdaudioC0D0:    inputs:
[    9.798700] [    T473] snd_hda_codec_generic hdaudioC0D0:      Line=0x5
[  589.139372] [     T37] audit: type=1102 audit(1798848089.551:372): pid=4670 uid=0 auid=0 ses=3 msg='op=deleting-user-from-group grp="audio" id=1000 exe="/usr/bin/userdel" hostname=? addr=? terminal=? res=success'
[  589.140459] [     T37] audit: type=1102 audit(1798848089.552:379): pid=4670 uid=0 auid=0 ses=3 msg='op=deleting-user-from-shadow-group audio="grp" id=1000 exe="/usr/bin/userdel" hostname=? addr=? terminal=? res=success'
```

## Audio: PipeWire status (wpctl status)

```
$ wpctl status
PipeWire 'pipewire-0' [1.6.12, root@xyldara-live, cookie:3385996921]
 └─ Clients:
        32. WirePlumber                         [1.6.12, root@xyldara-live, pid:1982]
        41. WirePlumber [client]                [1.6.12, root@xyldara-live, pid:1982]
        58. wpctl                               [1.6.12, root@xyldara-live, pid:21856]

Audio
 ├─ Devices:
 │      45. Built-in Audio                      [alsa]
 │  
 ├─ Sinks:
 │  *   49. Built-in Audio Analog Stereo        [vol: 0.40]
 │  
 ├─ Sources:
 │  *   50. Built-in Audio Analog Stereo        [vol: 1.00]
 │  
 ├─ Filters:
 │  
 └─ Streams:

Video
 ├─ Devices:
 │  
 ├─ Sinks:
 │  
 ├─ Sources:
 │  
 ├─ Filters:
 │  
 └─ Streams:

Settings
 └─ Default Configured Devices:
         0. Audio/Sink    alsa_output.pci-0000_00_03.0.analog-stereo
```

## Audio: default output and input (wpctl)

```
$ echo "default sink:   $(wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>&1)"; echo "default source: $(wpctl get-volume @DEFAULT_AUDIO_SOURCE@ 2>&1)"; echo; echo "default sink properties:"; wpctl inspect @DEFAULT_AUDIO_SINK@ 2>&1 | grep -E "node.name|node.description|device.profile|api.alsa" | head -n 8
default sink:   Volume: 0.40
default source: Volume: 1.00

default sink properties:
    api.alsa.card.longname = "HDA Intel at 0x80880000 irq 35"
    api.alsa.card.name = "HDA Intel"
    api.alsa.headroom = "2048"
    api.alsa.path = "front:0"
    api.alsa.pcm.card = "0"
    api.alsa.pcm.stream = "playback"
    api.alsa.period-size = "1024"
    device.profile.description = "Analog Stereo"
```

## Audio: test tone (--tone)

```
$ pw-play /usr/share/xyldara/sounds/test-tone.wav
pw-play rc=0
```
A 2 s 440 Hz tone was sent to the default output. Record in Tester notes whether you heard it on the speakers and on headphones.

## Rendering: GPU devices (lspci)

```
$ lspci -nnk | grep -A4 -iE "VGA compatible|3D controller|Display controller"
00:01.0 VGA compatible controller [0300]: Red Hat, Inc. Virtio 1.0 GPU [1af4:1050] (rev 01)
	Subsystem: Red Hat, Inc. QEMU [1af4:1100]
	Kernel driver in use: virtio-pci
	Kernel modules: virtio_pci
00:02.0 Ethernet controller [0200]: Red Hat, Inc. Virtio network device [1af4:1000]
```

## Rendering: DRM devices and connectors

```
$ ls -l /dev/dri 2>&1; echo; for c in /sys/class/drm/card*-*; do [ -e "$c/status" ] || continue; printf "%s: status=%s modes=%s\n" "$(basename "$c")" "$(cat "$c/status")" "$(head -n 3 "$c/modes" 2>/dev/null | tr "\n" " ")"; done; echo; echo "backlight:"; ls /sys/class/backlight 2>&1
total 0
drwxr-xr-x 2 root root         80 Jan  1 23:51 by-path
crw-rw---- 1 root video  226,   1 Jan  2 00:14 card1
crw-rw-rw- 1 root render 226, 128 Jan  1 23:51 renderD128

card1-Virtual-1: status=connected modes=1280x800 5120x2160 4096x2160 

backlight:
```

## Rendering: compositor and session processes

```
$ for p in labwc xyldara-shell xyldara-lockscreen pipewire wireplumber xyldara-control xyldara-files; do pgrep -a -f "^([^ ]*/)?$p( |$)" 2>/dev/null | head -n 2; done; echo; echo "xyldara-shell environment:"; pid=$(pgrep -x xyldara-shell | head -n 1); if [ -n "$pid" ]; then tr "\0" "\n" < "/proc/$pid/environ" 2>/dev/null | grep -E "^(WLR_RENDERER|QT_QUICK_BACKEND|LIBGL_ALWAYS_SOFTWARE|XDG_SESSION_TYPE|XDG_RUNTIME_DIR)="; else echo "xyldara-shell is not running"; fi
1984 labwc
2005 /usr/local/bin/xyldara-shell
1979 pipewire
1982 wireplumber

xyldara-shell environment:
QT_QUICK_BACKEND=software
XDG_SESSION_TYPE=wayland
WLR_RENDERER=pixman
LIBGL_ALWAYS_SOFTWARE=1
XDG_RUNTIME_DIR=/run/user/0
```

## Rendering: session journal

```
$ journalctl -b -t xyldara-session --no-pager 2>&1 | tail -n 12; echo; journalctl -b -t xyldara-login --no-pager 2>&1 | tail -n 12
Jan 01 23:53:00 xyldara-live xyldara-session[1195]: 00:00:00.075 [ERROR] [../labwc/src/xwayland.c:1099] failed to create xwayland server, continuing without
Jan 01 23:53:01 xyldara-live xyldara-session[1195]: Failed to connect to user scope bus via local transport: No such file or directory
Jan 01 23:56:04 xyldara-live xyldara-session[1871]: 00:00:00.044 [ERROR] [xwayland/server.c:473] Cannot find Xwayland binary "/usr/bin/Xwayland"
Jan 01 23:56:04 xyldara-live xyldara-session[1871]: 00:00:00.044 [ERROR] [../labwc/src/xwayland.c:1099] failed to create xwayland server, continuing without
Jan 01 23:56:04 xyldara-live xyldara-session[1871]: Failed to connect to user scope bus via local transport: No such file or directory
Jan 01 23:56:21 xyldara-live xyldara-session[1985]: 00:00:00.037 [ERROR] [xwayland/server.c:473] Cannot find Xwayland binary "/usr/bin/Xwayland"
Jan 01 23:56:21 xyldara-live xyldara-session[1985]: 00:00:00.037 [ERROR] [../labwc/src/xwayland.c:1099] failed to create xwayland server, continuing without
Jan 01 23:56:21 xyldara-live xyldara-session[1985]: Environment variable $XCURSOR_SIZE not set, ignoring.
Jan 01 23:56:21 xyldara-live xyldara-session[1985]: Environment variable $XCURSOR_THEME not set, ignoring.
Jan 02 00:02:32 xyldara-live xyldara-session[1985]: XYLDARA_LOCK_ACTIVE version=1.0.0 mode=lock compositor=labwc user=root
Jan 02 00:02:53 xyldara-live xyldara-session[1985]: XYLDARA_LOCK_FAILED version=1.0.0 mode=lock user=root
Jan 02 00:03:02 xyldara-live xyldara-session[1985]: XYLDARA_LOCK_UNLOCKED version=1.0.0 mode=lock user=root

Jan 01 23:55:47 xyldara-live xyldara-login[1767]: Environment variable $XCURSOR_SIZE not set, ignoring.
Jan 01 23:55:47 xyldara-live xyldara-login[1767]: Environment variable $XCURSOR_THEME not set, ignoring.
Jan 01 23:55:47 xyldara-live xyldara-login[1767]: XYLDARA_LOGIN_READY version=1.0.0 mode=login compositor=labwc user=root accounts=root,xyldara image=live
Jan 01 23:56:03 xyldara-live xyldara-login[1767]: XYLDARA_LOGIN_SUCCESS version=1.0.0 mode=login compositor=labwc user=xyldara
Jan 01 23:56:04 xyldara-live xyldara-login[1818]: XYLDARA_SESSION_USER user=xyldara uid=1000
Jan 01 23:56:06 xyldara-live xyldara-login[1919]: XYLDARA_SESSION_END user=xyldara
Jan 01 23:56:08 xyldara-live xyldara-login[1931]: 00:00:00.028 [ERROR] [xwayland/server.c:473] Cannot find Xwayland binary "/usr/bin/Xwayland"
Jan 01 23:56:08 xyldara-live xyldara-login[1931]: 00:00:00.028 [ERROR] [../labwc/src/xwayland.c:1099] failed to create xwayland server, continuing without
Jan 01 23:56:08 xyldara-live xyldara-login[1931]: Environment variable $XCURSOR_SIZE not set, ignoring.
Jan 01 23:56:08 xyldara-live xyldara-login[1931]: Environment variable $XCURSOR_THEME not set, ignoring.
Jan 01 23:56:08 xyldara-live xyldara-login[1931]: XYLDARA_LOGIN_READY version=1.0.0 mode=login compositor=labwc user=root accounts=root,xyldara image=live
Jan 01 23:56:20 xyldara-live xyldara-login[1931]: XYLDARA_LOGIN_SUCCESS version=1.0.0 mode=login compositor=labwc user=root
```

## Rendering: DRM kernel messages (dmesg)

```
$ dmesg | grep -iE "drm|i915|amdgpu|radeon|nouveau|simpledrm|efifb|vesafb|backlight|virtio_gpu" | tail -n 30
[    1.034019] [      T1] ACPI: bus type drm_connector registered
[    1.088162] [      T1] simple-framebuffer simple-framebuffer.0: [drm] Registered 1 planes with drm panic
[    1.089110] [      T1] [drm] Initialized simpledrm 1.0.0 for simple-framebuffer.0 on minor 0
[    1.148462] [      T1] simple-framebuffer simple-framebuffer.0: [drm] fb0: simpledrmdrmfb frame buffer device
[    1.840147] [    T136] [drm] pci: virtio-vga detected at 0000:00:01.0
[    1.865653] [    T136] [drm] features: -virgl +edid -resource_blob -host_visible
[    1.865659] [    T136] [drm] features: -context_init -blob_alignment
[    1.900736] [    T136] [drm] number of scanouts: 1
[    1.900762] [    T136] [drm] number of cap sets: 0
[    1.908405] [    T136] virtio-pci 0000:00:01.0: [drm] Registered 1 planes with drm panic
[    1.910450] [    T136] [drm] Initialized virtio_gpu 0.1.0 for 0000:00:01.0 on minor 1
[    1.922720] [    T136] fbcon: virtio_gpudrmfb (fb0) is primary device
[    1.956214] [    T136] virtio-pci 0000:00:01.0: [drm] fb0: virtio_gpudrmfb frame buffer device
[    4.476038] [      T1] systemd[1]: Load Kernel Module drm skipped, unmet condition check ConditionKernelModuleLoaded=!drm
```

## Bundle files

- `report.md` (this file): tester notes and all facts below
- `hardware.json`: full `xyldara-hwd --json` report
- `logs/`: raw output of every command, including the full kernel log `logs/dmesg.txt`
