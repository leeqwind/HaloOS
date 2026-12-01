# Running HaloOS in VMware Workstation 17

[Project home](../README.md) · [简体中文](zh-CN/vmware.md)

## Configure the virtual hardware

In Workstation Pro 17 on Windows, press **Ctrl+N**. Choose **Typical → I will install the operating system later → Other → Other 64-bit**. Name the VM and note its directory. You can keep the virtual disk created by the wizard. HaloOS boots from the optical drive. A wizard-created disk becomes usable for data when attached through a supported controller and initialized.

With the VM powered off, open **VM → Settings**.

| Location | Setting |
| --- | --- |
| Hardware → Memory, Processors | 256 MiB RAM, one processor with one core |
| Options → Advanced → Firmware type | Select UEFI and clear **Enable secure boot**. Select BIOS to exercise the legacy boot path. |
| Hardware → CD/DVD | Select **Use ISO image file**, browse to the built image, and enable **Connect at power on**. Use **Add → CD/DVD Drive** if the VM has no optical drive. |
| Hardware → Network Adapter | NAT provides access to external services. Host-only works for a service on the host. Enable **Connect at power on**. |

## Select the e1000 adapter and firmware

Close the powered-off VM's tab. Open its `.vmx` file in a text editor and update the following keys, adding any that are missing. Keep one entry per key. The driver expects `e1000`, ending in the digit zero.

~~~ini
firmware = "efi"
uefi.secureBoot.enabled = "FALSE"
ethernet0.virtualDev = "e1000"
~~~

For legacy BIOS, change the firmware line to `firmware = "bios"`. The Secure Boot setting applies to UEFI. Press **Ctrl+O** to reopen the saved `.vmx` and power on. Both firmware options boot the same ISO.

## Check the boot result

1. Click inside the chat screen, press **F1**, and run `version`. The output identifies the running version, x86_64 architecture, and firmware used for this boot.
2. Run `net` for the address and `ifconfig` for the `eth0` link, addresses, and DNS. If the guest reports `NIC not found: choose VMware e1000`, power it off and verify the adapter model in the `.vmx` you actually opened.
3. If firmware starts a network boot or cannot find an operating system, check the ISO path, optical drive connection, and **Connect at power on**. Use **VM → Power → Power On to Firmware** to select CDROM in the UEFI boot menu or move CD-ROM Drive ahead of the hard disk on the BIOS Boot page.
4. If `version` still shows an older release, check the file attached to the optical drive. When the host has locked the fixed filename, the build still produces a versioned ISO that can be mounted directly. [Build artifacts](build-and-test.md)

## Data disks and shutdown

To retain model settings or user files, power off the VM and use **Settings → Hardware → Add → Hard Disk** to create an IDE or SATA disk. A 0.5 GiB growable disk is sufficient for a small workspace. Use 1 GiB if the wizard accepts only whole numbers. Run `disk list` after boot to identify the disk before initializing it. [Data disk operations](storage-and-shell.md)

| Command | Guest behavior |
| --- | --- |
| `power` | Reports firmware power services, shutdown availability, and ACPI fixed power-button status |
| `shutdown` | Stops generation, lets processes finish, closes files, and flushes storage before powering off |
| `reboot` | Performs the same cleanup, then restarts the guest |

Running tasks have about two seconds to finish voluntarily. Flushing storage can take longer. A flush failure cancels the power action and reports the reason. `ACPI fixed power button: armed` indicates that the guest can receive fixed power-button events. It also handles a PS/2 power key. If Workstation's **Shut Down Guest** action requests VMware Tools, run `shutdown` inside HaloOS. Workstation's **Power Off** cuts virtual power immediately.
