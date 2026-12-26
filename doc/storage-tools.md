# Format a disk or prepare a board for SD boot

Open **Write image → Local Images → Erase / Format**. Back up your files first.
Both operations destroy data. Neither is intended for secure sanitization.

## Format a removable disk

Select **Disk / SD card** and choose the removable disk. Check the name, capacity
and device path, then type **ERASE** and select **Format disk**. ImageWriter
checks the selection again and replaces the partitions with one FAT32 volume.
The removable media filter requires 512-byte logical sectors and at least 64 MiB.

## Clear onboard storage

Prepare a bootable SD card and keep recovery firmware for your board available.
Remove the SD card and connect only the target board. Install the relevant
vendor tool in PATH or beside ImageWriter. On macOS, ImageWriter also checks
`/usr/local/bin`, `/opt/homebrew/bin` and `/opt/local/bin`.

| Board | USB mode | Required tool |
| --- | --- | --- |
| ORQA DTK / EVK with NXP i.MX8MP | Serial download | [NXP UUU](https://github.com/nxp-imx/mfgtools/releases) 1.4.193 or newer |
| Luckfox Pico Pro / Max, Mini, Ultra, Ultra W or Zero | MaskROM | [Rockchip upgrade_tool](https://wiki.luckfox.com/Luckfox-Pico-RV1106/Getting-Started/Image-flashing/) |

1. Select **ORQA / NXP** or **Luckfox Pico**. For Luckfox, select the exact
   model. Different boards share the same USB ID.
2. Select **Scan USB**. The first scan needs internet access. ImageWriter
   downloads the loader from the matching OpenHD firmware archive, verifies
   its SHA-256 checksum and caches it. It checks the checksum again before use.
3. Check the board and USB port. Type **ERASE** and select **Erase onboard storage**.
   Keep the board connected until the operation finishes. A failed operation
   may leave the board partially erased.
4. Power off, insert the prepared SD card and select SD boot if required.
   Erasing cannot override a fixed boot source. Use USB recovery to restore
   firmware if the board does not boot.

The ORQA loader runs in RAM. The erase script targets eMMC on MMC 2. It
requires matching primary and backup GPT headers, clears the first MiB of
each boot partition and the user area through the backup GPT, and disables
eMMC boot partition selection. It leaves space beyond the backup GPT untouched.
The Luckfox erase command delegates flash selection and NAND bad-block
management to the Rockchip loader.
