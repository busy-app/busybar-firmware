# Matter {#matter}

[Matter](https://en.wikipedia.org/wiki/Matter_(standard)) is a technical
standard for smart home and IoT devices that BUSY Bar implements and is
[certified for](https://csa-iot.org/csa_product/busy-bar/). If you write code
for BUSY Bar that integrates with its Matter subsystem, this page is for you.

The suggested way to test Matter functionality of the BUSY Bar is via
[chip-tool](https://project-chip.github.io/connectedhomeip-doc/development_controllers/chip-tool/chip_tool_guide.html).
"CHIP" stands for "Connected Home over IP", which used to be the name of the
standard before they changed it to Matter. `chip-tool` is a Matter network
("fabric") controller running on your computer. With it, you can issue low-level
Matter commands to BUSY Bar and test its behavior.

## Installing chip-tool {#installing-chip-tool}
On Linux (if you [have snapd](https://snapcraft.io/docs/installing-snapd/)):
```
sudo snap install chip-tool
```

On any other system, you will unfortunately have to
[build it from source](https://project-chip.github.io/connectedhomeip-doc/development_controllers/chip-tool/chip_tool_guide.html#building-from-source).

## Using chip-tool

### Networking
Your computer and BUSY Bar have to be able to reach each other via BUSY Bar's
Wi-Fi connection using IPv6. This means that:
  - The virtual Ethernet interface on BUSY Bar's USB port won't work. You have
    to connect the BUSY Bar to your Wi-Fi network.
  - If your home router doesn't route IPv6 packets correctly, Matter won't work.
  - If the BUSY Bar and your PC are connected to different local networks,
    Matter won't work.

### Obtaining your device's credentials {#obtaining-your-devices-credentials}
Every Matter device ships with a set of unique credentials which have to be
known in order to add it to a Matter network ("commission" into a "fabric").
They're encoded in the device's QR code and manual pairing code. On BUSY Bar,
they are shown in two places:

#### Via device's CLI
If you `telnet 10.0.4.20` and execute `matter`, then `comm`:
```
>: matter

   ↓  Matter  
  ↗ ↖ CLI     

  Switch: OFF

matter>: comm
Manual pairing code : 3326-440-4450
QR code payload     : MT:YNDA06.527KYM08W500
Ready to pair for   : 900 seconds
```

The two values you need are "Manual pairing code" ("3326-440-4450" in this case)
and "QR code payload" ("MT:YNDA06.527KYM08W500", with the "MT:"). You can write
them down, as they will never[*](#re-provisioning) change for your particular
device - they're assigned ("provisioned") once[*](#re-provisioning) during
manufacturing. Provisioning is not to be confused with commissioning.

#### Via device's UI
Go to SETTINGS > Smart home > Pair device and look at the back screen:

<img src="./images/matter_commissioning_info.png" width="400" alt="Screenshot of the back screen of the device, showing the QR code and manual pairing code">

(Please ignore the diagonal black stripe across the screen, that's a camera
artifact)

If you scan the displayed QR code, it's parsed as a plaintext one containing the
same "MT:" string from the CLI command. The manual codes also match.

#### Via local web
Go to [10.0.4.20](http://10.0.4.20), Settings > Smart home > Matter > Pair device:

<img src="./images/matter_commissioning_info_in_web_ui.png" width="400" alt="Screenshot of the local web interface, showing the QR code and manual pairing code">

Once again, it's the same QR code and manual code.

### Adding to a virtual network
Assuming you've [installed chip-tool](#installing-chip-tool), run the following
command:
```
snap run chip-tool interactive start
  # OR (if you had to build it manually):
./chip-tool interactive start
```

This launches an interactive shell of a Matter hub ("controller"). First, clear
its storage:
```
>>> storage clear-all                         
[1796370921.199] [71828:71828] [TOO] Command: storage clear-all 
[1796370921.199] [71828:71828] [TOO] Clearing Default storage
```

By default, `chip-tool` storage is located in `/tmp`, but I still clear it
anyways just in case. Next, parse the "setup payload" that you obtained (either
the QR code or the manual code):
```
>>> payload parse-setup-payload MT:YNDA06.527KYM08W500
[1796368849.569] [71828:71828] [TOO] Command: payload parse-setup-payload MT:YNDA06.527KYM08W500 
[1796368849.569] [71828:71828] [SPL] Parsing base38Representation: MT:YNDA06.527KYM08W500
[1796368849.574] [71828:71828] [SPL] Version:             0
[1796368849.574] [71828:71828] [SPL] VendorID:            5514
[1796368849.574] [71828:71828] [SPL] ProductID:           47873
[1796368849.574] [71828:71828] [SPL] Custom flow:         0    (STANDARD)
[1796368849.574] [71828:71828] [SPL] Discovery Bitmask:   0x04 (On IP network)
[1796368849.574] [71828:71828] [SPL] Long discriminator:  3527   (0xdc7)
[1796368849.574] [71828:71828] [SPL] Passcode:            7307140
>>> payload parse-setup-payload 3326-440-4450         
[1796368871.261] [71828:71828] [TOO] Command: payload parse-setup-payload 3326-440-4450 
[1796368871.261] [71828:71828] [SPL] Parsing decimalRepresentation: 3326-440-4450
[1796368871.261] [71828:71828] [SPL] Version:             0
[1796368871.261] [71828:71828] [SPL] VendorID:            0
[1796368871.261] [71828:71828] [SPL] ProductID:           0
[1796368871.261] [71828:71828] [SPL] Custom flow:         0    (STANDARD)
[1796368871.261] [71828:71828] [SPL] Discovery Bitmask:   UNKNOWN
[1796368871.261] [71828:71828] [SPL] Short discriminator: 13   (0xd)
[1796368871.261] [71828:71828] [SPL] Passcode:            7307140
```

The only value you need is `Passcode: 7307140`. You can, again, write it down,
as it will never[*](#re-provisioning) change for your device. You don't need to
parse both codes, either one is fine.

Next, actually perform the commissioning operation:
```
>>> pairing onnetwork 123 7307140 --bypass-attestation-verifier 1
  # LOTS of output
[1796371281.723] [71828:71866] [CTL] Commissioning complete for node ID 0x000000000000007B: success
  # several more lines of output
```

Replace `7307140` with your passcode. The `123` is the "Node ID" - the ID of
your device within this short-lived virtual Matter "fabric", it can be anything.

If at the same time your BUSY Bar CLI session was still open (inside the
`matter` command), it would have printed something like this:
```
[matter] Commissioning status: started
[matter] Commissioning status: complete
[matter] Fabrics count: 1
```

#### Troubleshooting

```
>>> pairing onnetwork 123 7307140 --bypass-attestation-verifier 1
[1796371601.987] [110761:110761] [TOO] Command: pairing onnetwork 123 7307140 --bypass-attestation-verifier 1
  # a lot of time passes
[1796371633.014] [110761:110790] [DIS] Timeout waiting for mDNS resolution.
  # even more time passes
>>>
```
This behavior indicates one of two things:
  - Your PC and the BUSY Bar are unable to reach each other via IPv6. Make sure
    that they're connected to the same Wi-Fi network.
  - Your BUSY Bar is not in commissioning mode. When you
    [obtain the credentials](#obtaining-your-devices-credentials) using any of
    the three ways, the device gets put into pairing mode for 15 minutes.

Weird certificate errors indicate the you're probably using an old unsecured
prototype BUSY Bar. Don't forget the `--bypass-attestation-verifier 1` option
for those devices.

### Core functions
BUSY Bar declares itself a simple on-off switch to the Matter fabric. When the
switch is ON, the BUSY mode is activated. When the switch is OFF, the BUSY mode
is deactivated. The BUSY Bar can also notify the fabric about a change of its
state.

```
>>> onoff read on-off 123 1
  # lots of output
[1796372772.363] [128605:128635] [TOO] Endpoint: 1 Cluster: 0x0000_0006 Attribute 0x0000_0000 DataVersion: 2340550310
[1796372772.363] [128605:128635] [TOO]   OnOff: FALSE
  # a few more lines of output
```

If you then active BUSY mode on the device by moving the mode switch and
pressing START and run the same command again:
```
>>> onoff read on-off 123 1
  # lots of output
[1796373016.259] [128605:128635] [TOO] Endpoint: 1 Cluster: 0x0000_0006 Attribute 0x0000_0000 DataVersion: 2340550311
[1796373016.259] [128605:128635] [TOO]   OnOff: TRUE
  # a few more lines of output
```

You can also control the device:
```
>>> onoff off 123 1
  # lots of output
[1796373062.233] [128605:128635] [DMG] Received Command Response Status for Endpoint=1 Cluster=0x0000_0006 Command=0x0000_0000 Status=0x0
  # a few more lines of output
```

The BUSY mode is deactivated. You can also activate it:
```
>>> onoff on 123 1
  # lots of output
[1796373099.043] [128605:128635] [DMG] Received Command Response Status for Endpoint=1 Cluster=0x0000_0006 Command=0x0000_0001 Status=0x0
  # a few more lines of output
```

### Testing subscriptions
Matter supports subscriptions, i.e. automatic notifications about state changes.

```
>>> onoff subscribe on-off 2 10 123 1
  # lots of output
[1796373249.010] [128605:128635] [DMG] Subscription established in 175ms with SubscriptionID = 0x5aeaa893 MinInterval = 2s MaxInterval = 10s Peer = 01:000000000000007B
  # a few more lines of output
```

The `2` is the _minimum_ number of seconds between state updates. This means
that if the state changes 5 times in 4 seconds, only 2 changes will be sent out.

The `10` is the _maximum_ number of seconds between state updates. This means
that if the state stays static for 15 seconds, an update confirming the current
state will be sent once.

Once you change BUSY Bar's state via the UI, `chip-tool` should notify you about
it:
```
  # activated BUSY mode
[1796373436.527] [128605:128635] [TOO] Endpoint: 1 Cluster: 0x0000_0006 Attribute 0x0000_0000 DataVersion: 2340550315
[1796373436.527] [128605:128635] [TOO]   OnOff: TRUE
  # deactivated BUSY mode
[1796373448.821] [128605:128635] [TOO] Endpoint: 1 Cluster: 0x0000_0006 Attribute 0x0000_0000 DataVersion: 2340550316
[1796373448.821] [128605:128635] [TOO]   OnOff: FALSE
```

### Removing from the virtual network
The cleanest way is:
```
>>> pairing unpair 123
  # lots of output
[1796374625.362] [156935:156962] [CTL] Remove Current Fabric succeeded.
[1796374625.362] [156935:156962] [TOO] Device unpair completed with success: 000000000000007B
  # a few more lines of output
```

This notifies the device that it's been removed and cleans up local storage. If
at the same time your BUSY Bar CLI session was still open (inside the `matter`
command), it would have printed something like this:
```
[matter] Fabrics count: 0
```

If you go to SETTINGS > Smart home > Forget all pairings, `chip-tool` will never
be notified about the removal.

If you execute
```
>>> storage clear-all
[1796374771.668] [156935:156935] [TOO] Command: storage clear-all 
[1796374771.668] [156935:156935] [TOO] Clearing Default storage
```
the BUSY Bar will never be notified about the removal.

These one-way removals are fine, but I prefer `pairing unpair 123` whenever I can.

## Re-provisioning {#re-provisioning}
If you have a BUSY Bar with an unsecured Si917 (all f21's and some f22's), you
can re-provision its credentials, thus changing its passcode, manual code, QR
code and other information. There's absolutely no need to do this complicated
operation unless you want to change the identity of your prototype device. It's
impossible to do on production BUSY Bars.

### Certificate generation
First, you need to clone the [Matter source repo](https://github.com/project-chip/connectedhomeip)
somewhere. You also need to have built the [chip-cert](https://project-chip.github.io/connectedhomeip-doc/src/tools/chip-cert/README.html) tool. There's a prebuilt AppImage of `chip-cert` for x86-64 Linux [here](https://raw.githubusercontent.com/portasynthinca3/chip-cert/refs/heads/master/chip-cert-x86_64.AppImage).

Set environment variables:
  - `MATTER_DIR` should point to the cloned Matter source repo
  - `CHIP_CERT` should point to the executable `chip-cert` binary for your
     platform, e.g. the AppImage provided above

Go to `scripts/test_certs/matter/`. Run `./gen-creds.sh test 3`. This will
generate new test certificates.

Then, go back to the root of the firmware repo. Run `./fbt matter_provision`.
Once it finishes, reboot the device. You're all set.
