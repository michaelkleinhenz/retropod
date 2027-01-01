# Files for the Anbernic RG SP

See `docs/rg-sp.md` for the device. What comes from elsewhere:

| Files | From | Licence |
|---|---|---|
| `linux/patches`, `linux/rocknix.config`, `uboot/*_defconfig`, `uboot/patches`, `tf-a` | [ROCKNIX](https://github.com/ROCKNIX/distribution) at 6031694, `projects/ROCKNIX`. Each patch names its author | GPL-2.0; TF-A patch BSD-3-Clause like TF-A |
| `linux/firmware/panels` | the same: the setup commands of the display panel, as its original system sends them | not stated |

`linux/linux.fragment`, `uboot/uboot.fragment`, the device tree and the scripts are RetroPod's own.
