# YeeYeeOS hardware test report

- Tool: yee-hw-report 0.7.0 (YeeYeeOS Linux 0.7.0 live image)
- Collected: 2026-12-30 19:48:44 UTC
- Kernel: 7.3.11-arch1-2
- Hostname: yee-live
- Bundle: /tmp/yee-hw-kit/yee-hw-report-20261230-194844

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

## Hardware: yee-hwd --summary

```
$ yee-hwd --summary
YeeYeeOS hardware report
  System:  YeeYeeOS Linux 0.7.0 Developer Preview
  Kernel:  7.3.11-arch1-2 (x86_64)
  Machine: QEMU Standard PC (Q35 + ICH9, 2009)
  CPU:     AMD Ryzen 7 3800X 8-Core Processor x2
  Memory:  1447 MiB
  GPU:     Red Hat, Inc. Virtio 1.0 GPU [1af4:1050] (rev 01) [virtio-pci]
  Network: enp0s2 up [virtio_net] 10.0.2.15/24
  Audio:   HDA Intel [HDA-Intel]
```

## Hardware: yee-hwd --json

The full JSON report is saved next to this file as `hardware.json` (schema 1).

## System: identity

```
$ uname -a; echo; cat /etc/os-release; echo; for f in sys_vendor product_name product_version bios_version bios_date board_name; do printf "dmi.%s=%s\n" "$f" "$(cat /sys/class/dmi/id/$f 2>/dev/null)"; done
Linux yee-live 7.3.11-arch1-2 #1 SMP PREEMPT_DYNAMIC Thu, 24 Dec 2026 19:23:27 +0000 x86_64 GNU/Linux

NAME="YeeYeeOS Linux"
PRETTY_NAME="YeeYeeOS Linux 0.7.0 Developer Preview"
ID=yeeyeeos
ID_LIKE=arch
BUILD_ID=rolling
ANSI_COLOR="1;37;41"
HOME_URL="https://github.com/TTvDaggerFN/YeeYeeOS"
DOCUMENTATION_URL="https://github.com/TTvDaggerFN/YeeYeeOS/tree/linux-foundation/docs"
SUPPORT_URL="https://github.com/TTvDaggerFN/YeeYeeOS/issues"
BUG_REPORT_URL="https://github.com/TTvDaggerFN/YeeYeeOS/issues"
LOGO=yeeyeeos
VERSION_ID=0.7.0
VERSION="0.7.0 Developer Preview (System Integration)"
VERSION_CODENAME=SystemIntegration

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
[    0.064253] [      T0] Spectre V2 : Enabling Speculation Barrier for firmware calls
[    3.499223] [      T1] systemd[1]: Clear SysFail Entry If The Boot Is Successful skipped, unmet condition check ConditionPathExists=/sys/firmware/efi/efivars/LoaderEntrySysFail-4a67b082-0a4c-41cf-b6c7-440b29bb8c4f
[    3.499280] [      T1] systemd[1]: Clear Stale Hibernate Storage Info skipped, unmet condition check ConditionPathExists=/sys/firmware/efi/efivars/HibernateLocation-8cf2644b-4b0b-428f-9387-6d876050dc67
[  496.400264] [     T79] faux_driver regulatory: Direct firmware load for regulatory.db failed with error -2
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
[    0.000000] [      T0] x86 CPU feature dependency check failure: CPU0 has '18*32+31' enabled but '18*32+26' disabled. Kernel might be fine, but no guarantees.
[    1.434860] [      T1] RAS: Correctable Errors collector initialized.
[    3.089620] [    T349] systemd-imds-generator[349]: Failed to open hwdb: No such file or directory
[    3.103630] [    T337] (generato[337]: '/usr/lib/systemd/system-generators/systemd-imds-generator' failed with exit status 1.
[    3.222664] [      T1] systemd[1]: Failed to preset all unit: Unit /etc/systemd/system/systemd-networkd-wait-online.service is masked
[    3.222706] [      T1] systemd[1]: Failed to preset all unit: Unit /etc/systemd/system/systemd-networkd.service is masked
[    3.222738] [      T1] systemd[1]: Created symlink '/etc/systemd/system/sysinit.target.wants/systemd-boot-clear-sysfail.service' → '/usr/lib/systemd/system/systemd-boot-clear-sysfail.service'.
[    3.499223] [      T1] systemd[1]: Clear SysFail Entry If The Boot Is Successful skipped, unmet condition check ConditionPathExists=/sys/firmware/efi/efivars/LoaderEntrySysFail-4a67b082-0a4c-41cf-b6c7-440b29bb8c4f
[   39.522833] [     T37] audit: type=1100 audit(1798659340.844:146): pid=607 uid=0 auid=0 ses=1 msg='op=PAM:authentication grantors=? acct="root" exe="/usr/local/bin/yee-lockscreen" hostname=? addr=? terminal=? res=failed'
[   41.714868] [    T607] YEEYEEOS_LOGIN_FAILED version=0.7.0 mode=login user=root
[  122.786798] [     T37] audit: type=1100 audit(1798659424.108:171): pid=1508 uid=0 auid=0 ses=1 msg='op=PAM:authentication grantors=? acct="root" exe="/usr/local/bin/yee-lockscreen" hostname=yee-live addr=? terminal=tty1 res=failed'
[  124.160083] [   T1508] YEEYEEOS_LOCK_FAILED version=0.7.0 mode=lock user=root
[  496.400264] [     T79] faux_driver regulatory: Direct firmware load for regulatory.db failed with error -2
[  496.400267] [     T79] cfg80211: failed to load regulatory.db
[  563.390084] [   T1954] wlan0: deauthenticated from 02:00:00:00:01:00 (Reason: 15=4WAY_HANDSHAKE_TIMEOUT)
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
enp0s2           UP             10.0.2.15/24 fec0::c0cd:4f92:76d8:a3e8/64 fe80::2f12:754c:97a:eb00/64 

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
172.66.147.243  STREAM example.com
172.66.147.243  DGRAM  
172.66.147.243  RAW    

ping -c 2 -W 2 1.1.1.1:
PING 1.1.1.1 (1.1.1.1) 56(84) bytes of data.
From 10.0.2.2 icmp_seq=1 Destination Net Unreachable
From 10.0.2.2 icmp_seq=2 Destination Net Unreachable

--- 1.1.1.1 ping statistics ---
2 packets transmitted, 0 received, +2 errors, 100% packet loss, time 1001ms

ping rc=1
```

## Network: driver firmware messages (dmesg)

```
$ dmesg | grep -iE "iwlwifi|rtl|r8169|ath[0-9]|ath10k|ath11k|mt76|brcm|bcma|firmware.*(failed|error)|NetworkManager" | tail -n 25
[   53.979116] [     T37] audit: type=1111 audit(1798659355.300:149): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=device-disconnect interface="enp0s2" ifindex=2 pid=882 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[   54.595140] [     T37] audit: type=1111 audit(1798659355.916:151): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-activate uuid=2284b6f2-4575-3d38-bb30-666f5c73585e name=576972656420636F6E6E656374696F6E2031 pid=927 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[   54.602733] [     T37] audit: type=1300 audit(1798659355.922:152): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffec94d1f90 a2=a8 a3=0 items=0 ppid=1 pid=500 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[   54.738196] [     T37] audit: type=1300 audit(1798659356.059:153): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffec94d1f90 a2=a8 a3=0 items=0 ppid=1 pid=500 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[   55.984455] [     T37] audit: type=1111 audit(1798659357.305:156): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=radio-control arg="wireless-enabled:on" pid=1018 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[   69.522784] [     T37] audit: type=1111 audit(1798659370.843:161): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=device-disconnect interface="enp0s2" ifindex=2 pid=1169 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[   73.719254] [     T37] audit: type=1111 audit(1798659375.040:163): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-activate uuid=2284b6f2-4575-3d38-bb30-666f5c73585e name=576972656420636F6E6E656374696F6E2031 pid=1242 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[   73.729001] [     T37] audit: type=1300 audit(1798659375.050:164): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffec94d1f90 a2=a8 a3=0 items=0 ppid=1 pid=500 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[   73.905648] [     T37] audit: type=1300 audit(1798659375.225:165): arch=c000003e syscall=321 success=yes exit=27 a0=5 a1=7ffec94d1f90 a2=a8 a3=0 items=0 ppid=1 pid=500 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[   78.095005] [     T37] audit: type=1111 audit(1798659379.417:167): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=radio-control arg="wireless-enabled:off" pid=1315 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[   82.525348] [     T37] audit: type=1111 audit(1798659383.847:168): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=radio-control arg="wireless-enabled:on" pid=1388 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  496.400264] [     T79] faux_driver regulatory: Direct firmware load for regulatory.db failed with error -2
[  496.624940] [     T37] audit: type=1111 audit(1798659797.946:193): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=device-managed interface="wlan1" ifindex=4 pid=1984 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  555.651134] [     T37] audit: type=1111 audit(1798659856.972:204): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-add-activate uuid=8943af6f-f874-40e8-8e41-575f23f90d39 name="YeeYee-Lab" pid=2869 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  585.525293] [     T37] audit: type=1111 audit(1798659886.846:205): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-update uuid=8943af6f-f874-40e8-8e41-575f23f90d39 name="YeeYee-Lab" args=802-11-wireless-security.psk pid=3101 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  585.528757] [     T37] audit: type=1111 audit(1798659886.849:206): pid=500 uid=0 auid=4294967295 ses=4294967295 msg='op=connection-activate uuid=8943af6f-f874-40e8-8e41-575f23f90d39 name="YeeYee-Lab" pid=3101 uid=0 result=success exe="/usr/bin/NetworkManager" hostname=? addr=? terminal=? res=success'
[  592.280111] [     T37] audit: type=1300 audit(1798659893.600:207): arch=c000003e syscall=321 success=yes exit=36 a0=5 a1=7ffec94d1f90 a2=a8 a3=0 items=0 ppid=1 pid=500 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[  592.435938] [     T37] audit: type=1300 audit(1798659893.756:209): arch=c000003e syscall=321 success=yes exit=36 a0=5 a1=7ffec94d1f90 a2=a8 a3=0 items=0 ppid=1 pid=500 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="NetworkManager" exe="/usr/bin/NetworkManager" key=(null)
[  806.564863] [     T37] audit: type=1300 audit(1798660107.885:354): arch=c000003e syscall=46 success=yes exit=221 a0=6 a1=7f507173ce30 a2=4000 a3=0 items=0 ppid=1 pid=500 auid=4294967295 uid=0 gid=0 euid=0 suid=0 fsuid=0 egid=0 sgid=0 fsgid=0 tty=(none) ses=4294967295 comm="gdbus" exe="/usr/bin/NetworkManager" key=(null)
```

## Audio: ALSA cards and devices

```
$ cat /proc/asound/cards 2>&1; echo; echo "/dev/snd:"; ls -l /dev/snd 2>&1; echo; echo "/proc/asound/modules:"; cat /proc/asound/modules 2>&1
 0 [Intel          ]: HDA-Intel - HDA Intel
                      HDA Intel at 0x80880000 irq 32

/dev/snd:
total 0
drwxr-xr-x 2 root root       60 Dec 30 19:35 by-path
crw-rw---- 1 root audio 116,  5 Dec 30 19:35 controlC0
crw-rw---- 1 root audio 116,  4 Dec 30 19:35 hwC0D0
crw-rw---- 1 root audio 116,  3 Dec 30 19:35 pcmC0D0c
crw-rw---- 1 root audio 116,  2 Dec 30 19:46 pcmC0D0p
crw-rw---- 1 root audio 116,  1 Dec 30 19:35 seq
crw-rw---- 1 root audio 116, 33 Dec 30 19:35 timer

/proc/asound/modules:
 0 snd_hda_intel
```

## Audio: kernel messages (dmesg)

```
$ dmesg | grep -iE "snd|hda|sof-audio|sound|audio" | tail -n 25
[    6.393554] [    T463] snd_hda_codec_generic hdaudioC0D0: autoconfig for Generic: line_outs=1 (0x3/0x0/0x0/0x0/0x0) type:line
[    6.393558] [    T463] snd_hda_codec_generic hdaudioC0D0:    speaker_outs=0 (0x0/0x0/0x0/0x0/0x0)
[    6.393560] [    T463] snd_hda_codec_generic hdaudioC0D0:    hp_outs=0 (0x0/0x0/0x0/0x0/0x0)
[    6.393561] [    T463] snd_hda_codec_generic hdaudioC0D0:    mono: mono_out=0x0
[    6.393562] [    T463] snd_hda_codec_generic hdaudioC0D0:    inputs:
[    6.393563] [    T463] snd_hda_codec_generic hdaudioC0D0:      Line=0x5
```

## Audio: PipeWire status (wpctl status)

```
$ wpctl status
PipeWire 'pipewire-0' [1.6.12, root@yee-live, cookie:3440801588]
 └─ Clients:
        32. WirePlumber                         [1.6.12, root@yee-live, pid:771]
        41. WirePlumber [client]                [1.6.12, root@yee-live, pid:771]
        58. wpctl                               [1.6.12, root@yee-live, pid:5468]

Audio
 ├─ Devices:
 │      42. Built-in Audio                      [alsa]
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
    api.alsa.card.longname = "HDA Intel at 0x80880000 irq 32"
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
$ pw-play /usr/share/yeeyee/sounds/test-tone.wav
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
drwxr-xr-x 2 root root         80 Dec 30 19:35 by-path
crw-rw---- 1 root video  226,   1 Dec 30 19:47 card1
crw-rw-rw- 1 root render 226, 128 Dec 30 19:35 renderD128

card1-Virtual-1: status=connected modes=1280x800 5120x2160 4096x2160 

backlight:
```

## Rendering: compositor and session processes

```
$ for p in labwc yee-shell yee-lockscreen pipewire wireplumber yee-settings yee-files; do pgrep -a -x "$p" 2>/dev/null | head -n 2; done; echo; echo "yee-shell environment:"; pid=$(pgrep -x yee-shell | head -n 1); if [ -n "$pid" ]; then tr "\0" "\n" < "/proc/$pid/environ" 2>/dev/null | grep -E "^(WLR_RENDERER|QT_QUICK_BACKEND|LIBGL_ALWAYS_SOFTWARE|XDG_SESSION_TYPE|XDG_RUNTIME_DIR)="; else echo "yee-shell is not running"; fi
772 labwc
795 /usr/local/bin/yee-shell
768 pipewire
771 wireplumber

yee-shell environment:
QT_QUICK_BACKEND=software
XDG_SESSION_TYPE=wayland
WLR_RENDERER=pixman
LIBGL_ALWAYS_SOFTWARE=1
XDG_RUNTIME_DIR=/run/user/0
```

## Rendering: session journal

```
$ journalctl -b -t yee-session --no-pager 2>&1 | tail -n 12; echo; journalctl -b -t yee-login --no-pager 2>&1 | tail -n 12
Dec 30 19:35:52 yee-live yee-session[773]: 00:00:00.055 [ERROR] [xwayland/server.c:473] Cannot find Xwayland binary "/usr/bin/Xwayland"
Dec 30 19:35:52 yee-live yee-session[773]: 00:00:00.055 [ERROR] [../labwc/src/xwayland.c:1099] failed to create xwayland server, continuing without
Dec 30 19:35:52 yee-live yee-session[773]: Environment variable $XCURSOR_SIZE not set, ignoring.
Dec 30 19:35:52 yee-live yee-session[773]: Environment variable $XCURSOR_THEME not set, ignoring.
Dec 30 19:36:45 yee-live yee-session[773]: YEEYEEOS_LOCK_ACTIVE version=0.7.0 mode=lock compositor=labwc user=root
Dec 30 19:37:05 yee-live yee-session[773]: YEEYEEOS_LOCK_FAILED version=0.7.0 mode=lock user=root
Dec 30 19:37:13 yee-live yee-session[773]: YEEYEEOS_LOCK_UNLOCKED version=0.7.0 mode=lock user=root

Dec 30 19:35:11 yee-live yee-login[591]: 00:00:00.156 [ERROR] [xwayland/server.c:473] Cannot find Xwayland binary "/usr/bin/Xwayland"
Dec 30 19:35:11 yee-live yee-login[591]: 00:00:00.156 [ERROR] [../labwc/src/xwayland.c:1099] failed to create xwayland server, continuing without
Dec 30 19:35:11 yee-live yee-login[591]: Environment variable $XCURSOR_SIZE not set, ignoring.
Dec 30 19:35:11 yee-live yee-login[591]: Environment variable $XCURSOR_THEME not set, ignoring.
Dec 30 19:35:11 yee-live yee-login[591]: YEEYEEOS_LOGIN_READY version=0.7.0 mode=login compositor=labwc user=root
Dec 30 19:35:43 yee-live yee-login[591]: YEEYEEOS_LOGIN_FAILED version=0.7.0 mode=login user=root
Dec 30 19:35:51 yee-live yee-login[591]: YEEYEEOS_LOGIN_SUCCESS version=0.7.0 mode=login compositor=labwc user=root
```

## Rendering: DRM kernel messages (dmesg)

```
$ dmesg | grep -iE "drm|i915|amdgpu|radeon|nouveau|simpledrm|efifb|vesafb|backlight|virtio_gpu" | tail -n 30
[    1.157445] [      T1] ACPI: bus type drm_connector registered
[    1.178749] [      T1] simple-framebuffer simple-framebuffer.0: [drm] Registered 1 planes with drm panic
[    1.179481] [      T1] [drm] Initialized simpledrm 1.0.0 for simple-framebuffer.0 on minor 0
[    1.269259] [      T1] simple-framebuffer simple-framebuffer.0: [drm] fb0: simpledrmdrmfb frame buffer device
[    1.706300] [    T132] [drm] pci: virtio-vga detected at 0000:00:01.0
[    1.729861] [    T132] [drm] features: -virgl +edid -resource_blob -host_visible
[    1.729863] [    T132] [drm] features: -context_init -blob_alignment
[    1.734178] [    T132] [drm] number of scanouts: 1
[    1.734199] [    T132] [drm] number of cap sets: 0
[    1.736054] [    T132] virtio-pci 0000:00:01.0: [drm] Registered 1 planes with drm panic
[    1.738872] [    T132] [drm] Initialized virtio_gpu 0.1.0 for 0000:00:01.0 on minor 1
[    1.746114] [    T132] fbcon: virtio_gpudrmfb (fb0) is primary device
[    1.786822] [    T132] virtio-pci 0000:00:01.0: [drm] fb0: virtio_gpudrmfb frame buffer device
[    3.496468] [      T1] systemd[1]: Load Kernel Module drm skipped, unmet condition check ConditionKernelModuleLoaded=!drm
```

## Bundle files

- `report.md` (this file): tester notes and all facts below
- `hardware.json`: full `yee-hwd --json` report
- `logs/`: raw output of every command, including the full kernel log `logs/dmesg.txt`
