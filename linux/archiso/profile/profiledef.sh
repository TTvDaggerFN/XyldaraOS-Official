#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
# YeeYeeOS Linux archiso profile definition (UEFI systemd-boot, x86_64).

iso_name="yeeyeeos"
iso_label="YEEYEE_$(date --date="@${SOURCE_DATE_EPOCH:-$(date +%s)}" +%Y%m)"
iso_publisher="YeeYeeDevelopment"
iso_application="YeeYeeOS Linux Developer Preview"
iso_version="$(date --date="@${SOURCE_DATE_EPOCH:-$(date +%s)}" +%Y.%m.%d)"
install_dir="yee"
bootmodes=('uefi.systemd-boot')
pacman_conf="pacman.conf"
airootfs_image_type="squashfs"
airootfs_image_tool_options=('-comp' 'zstd' '-Xcompression-level' '15' '-b' '1M')
bootstrap_tarball_compression=('zstd' '-c' '-T0' '--auto-threads=logical' '--long' '-19')
file_permissions=(
  ["/etc/shadow"]="0:0:400"
  ["/root"]="0:0:750"
  ["/usr/local/bin/yee-welcome"]="0:0:755"
  ["/usr/local/bin/yee-release"]="0:0:755"
  ["/usr/local/bin/yee-session"]="0:0:755"
  ["/usr/local/bin/yee-shell"]="0:0:755"
  ["/usr/local/bin/yee-hwd"]="0:0:755"
  ["/usr/local/bin/yee-settings"]="0:0:755"
  ["/usr/local/bin/yee-files"]="0:0:755"
  ["/usr/local/bin/yee-login"]="0:0:755"
  ["/usr/local/bin/yee-lockscreen"]="0:0:755"
  ["/usr/local/bin/yee-wifi-sim"]="0:0:755"
  ["/etc/xdg/labwc/autostart"]="0:0:755"
  ["/etc/yee-login/labwc/rc.xml"]="0:0:644"
  ["/etc/pam.d/yee-login"]="0:0:644"
  ["/root/.bash_profile"]="0:0:644"
)
