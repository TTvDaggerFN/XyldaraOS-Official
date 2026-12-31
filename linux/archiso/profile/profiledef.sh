#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
# XYLDARA OS archiso profile definition (UEFI systemd-boot, x86_64).

iso_name="xyldaraos"
iso_label="XYLDARA_$(date --date="@${SOURCE_DATE_EPOCH:-$(date +%s)}" +%Y%m)"
iso_publisher="YeeYeeDevelopment"
iso_application="XYLDARA OS Developer Preview"
iso_version="$(date --date="@${SOURCE_DATE_EPOCH:-$(date +%s)}" +%Y.%m.%d)"
install_dir="xyldara"
bootmodes=('uefi.systemd-boot')
pacman_conf="pacman.conf"
airootfs_image_type="squashfs"
airootfs_image_tool_options=('-comp' 'zstd' '-Xcompression-level' '15' '-b' '1M')
bootstrap_tarball_compression=('zstd' '-c' '-T0' '--auto-threads=logical' '--long' '-19')
file_permissions=(
  ["/etc/shadow"]="0:0:400"
  ["/root"]="0:0:750"
  ["/usr/local/bin/xyldara-welcome"]="0:0:755"
  ["/usr/local/bin/xyldara-splash"]="0:0:755"
  ["/usr/local/bin/xyldara-hw-report"]="0:0:755"
  ["/usr/local/bin/xyldara-release"]="0:0:755"
  ["/usr/local/bin/xyldara-session"]="0:0:755"
  ["/usr/local/bin/xyldara-shell"]="0:0:755"
  ["/usr/local/bin/xyldara-hwd"]="0:0:755"
  ["/usr/local/bin/xyldara-control"]="0:0:755"
  ["/usr/local/bin/xyldara-files"]="0:0:755"
  ["/usr/local/bin/xyldara-login"]="0:0:755"
  ["/usr/local/bin/xyldara-lockscreen"]="0:0:755"
  ["/usr/local/bin/xyldara-wifi-sim"]="0:0:755"
  ["/usr/local/bin/xyldara-xyr"]="0:0:755"
  ["/usr/local/bin/xyldara-xyr-sample"]="0:0:755"
  ["/etc/xdg/labwc/autostart"]="0:0:755"
  ["/etc/xyldara-login/labwc/rc.xml"]="0:0:644"
  ["/etc/pam.d/xyldara-login"]="0:0:644"
  ["/root/.bash_profile"]="0:0:644"
)
