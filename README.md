# Wireless Adapter Spoofer
This project uses a Renesas RA4M1 to mimic a GBA wireless adapter, sending Mystery events and trade requests for FireRed and LeafGreen. 

A python application allows the user to inject pokemon into the game via the union room, send money through event cards, unlock wonder cards such as Navel Rock.

I do not have a genuine cartridge of Emerald, when I can eventually get one, I will test the functionality on the game, and add the Emerald Mystery Gift.

Disclaimer: I accept no responsibility for any damage caused while using the application, this is a POC. I have not experienced any issues while developing the project, I have used a legitimate copy of FireRed during testing and debugging. Event and shinies were sent up to a Repo cart ( I don't have a real cart) of platinum without issue.
This is a fan made project, it has not made in collaboration with any company, including Nintendo or GameFreak.

## Required tools
- Seeed Renesas RA4M1
- Gameboy Advance SP
- Link cable with five required lines (Not all link cables have all the required lines, all lines but VCC required)
- Custom wired board (see wiring)
- USB-C data cable, a charge only cable does not show a COM port
- Renesas Flash Programmer for flashing (see [Building and flashing](#building-and-flashing)). e2 studio with FSP 6.5.0 is only needed to change the firmware
- Python 3 on the PC for the companion

## Wiring
A DIY connector wires the XIAO to a GBA link cable. Not all GBA Link cables have all the required internal wires. This adapter requires all connections but VCC to be required. The DIY connector used here was made from a 4 device link cable, which had all wires present but VCC.

SC is Serial clock
SD is Serial Data
SI is Serial into the GBA
SO is Serial out of the GBA

<img width="542" height="342" alt="image" src="https://github.com/user-attachments/assets/f740b253-92b7-4936-a806-44171ab7f43c" />

Each signal goes through a 220 ohm resistor. Here is the schematic for wiring the board. This image is a bottom up view of the board.

<img width="542" alt="Wiring schematic, bottom up view of the board" src="schematic.png" />

Here are examples of a protoboard.

<img width="400" alt="Protoboard, photo 1" src="protoboard%20(1).jpg" /> <img width="400" alt="Protoboard, photo 2" src="protoboard%20(2).jpg" />

| GBA link pin | XIAO pin | RA4M1 pin | Notes |
| :--- | :---: | :---: | :---: |
| 1 VCC | Not connected | | |
| 2 SO | D10, and a wire bridging D10 to D1 | P109 and P000 | SPI1 reads the data on D10, the interrupt on D1 sees the handshake |
| 3 SI | D9 | P110 | |
| 4 SD | D2 | P001 | Also a 10k resistor from D2 to GND. A floating SD picks up mains hum and keeps resetting the spoofer |
| 5 SC | D8 | P111 | |
| 6 GND | GND | | Direct, no resistor |

The XIAO is powered from its USB-C port, its 5V and 3V3 pins are not connected.

## Building and flashing
The firmware was built in e2 studio with FSP 6.5.0, I haven't used FSP with visual studio but it is supported. The XIAO has no debugger on it, so it is flashed over its USB-C port with Renesas Flash Programmer (RFP), through RA4M1's boot mode.

I have put the .hex I use in the repo, ra4_spoofer.hex, so it is not required to install e2 studio or such to use the spoofer. The e2 studio project it was built from is there also.

### Flashing
1. Connect the RA4M1 with a USB-C cable and put it into boot mode: hold BOOT, tap RESET, release BOOT. A new COM port should appear in Device Manager. If no port appears then the board is not in boot mode, or the cable is charge only.

2. Open a Command Prompt in the folder with the .hex and flash it with rfp-cli. The PATH line is for RFP V3.23, change it to the version you have installed:
```
set PATH=%PATH%;C:\Program Files (x86)\Renesas Electronics\Programming Tools\Renesas Flash Programmer V3.23
rfp-cli -d RA -lp
rfp-cli -d RA -port COM{Your COM port} -file ra4_spoofer.hex -p
```
-lp lists the COM ports, swap {Your COM port} for the boot mode port which appears on your device. The boot mode only accepts one connection each time the board goes into it, so if rfp-cli gives E3000105 put the board back into boot mode and run it again.

3. Tap RESET. The RGB LED goes red, the spoofer is running with nothing loaded. A "USB Serial Device" COM port now shows up in Device Manager, with a different number to the boot mode port. This is the port the companion connects to.

### Building it yourself
This is only needed to change the firmware. Import the archive into e2 studio with File > Import > General > Existing Projects into Workspace, pick Select archive file, then build. If the build cannot find the FSP files, open configuration.xml and press Generate Project Content first. The new .hex is in the project's Debug folder, named after the project, and is flashed the same way as above.

## Using it
The spoofer is controlled from a python application on the PC, the companion. It needs Python 3 with tkinter and pyserial. From the folder that holds the companion folder:

```
pip install pyserial
python -m companion
```

Pick the XIAO's COM port, the "USB Serial Device" one, and press **Connect**. The RGB LED on the board shows what the spoofer is doing:

| LED | Meaning |
| :--- | :---: |
| Red | Nothing loaded, the GBA will not find anything |
| Green | A gift or a trade is loaded and waiting for a GBA |
| Blue | A GBA has connected, the gift or the trade is running or done |

### Mystery Gift
1. In the Events tab pick a gift and press **Send to the board**. The Aurora Ticket and the Mystic Ticket are included, and you can make your own Pokemon, money or item gift.
2. On the GBA open Mystery Gift and choose to receive a Wonder Card over wireless. The spoofer shows up as STATION, select it.
3. When the card has been received, talk to the delivery man on the second floor of any Pokemon Center to get the gift.

### Trading
1. In the Trade tab make the Pokemon you want, pick the type of Pokemon the spoofer asks for in return, and press **Put on the board**.
2. On the GBA go into the Union Room and check the Trading Board. Pick the entry from STATION and offer a Pokemon of the type it asks for.
3. The trade then runs like a normal trade. The Pokemon you traded away is saved by the companion as a .pk3 file in the received_pokemon folder.

A gift or a trade is only given once by default. Tick **Stay armed after a delivery** or **Stay on the board after a trade** to keep it loaded.

## How it works
The GBA SP uses a wierd version of SPI to communicate with the wireless adapter. The protocol includes the role of Slave and Master switching regularly during the communication. However, only the ownership of the clock changes. MISO AND MOSI are better looked at as GBASI and GBASO.

By default, the GBA is the master. When the wireless adapter becomes the master, the wireless adapter will control the Serial Clock line. SO and SI are always in respect to the GBA, not in respect to the current master.

1. Communication initialises with GBA pulling the SD line high for 1.1ms, as a reset pulse. In this project, SD is only used to receive the reset pulse from the GBA.
2. The login handshake follows. The communication is 32 bit, and the GBA and the spoofer pass "NINTENDO" back and forth two letters at a time. It ends with 0x8001, a sort of magic number which acts as the ID for the wireless adapter.
3. After the reset and string handshake, the following communications will be command based. A command is transmitted with the structure 0x9966LLCC. LL is the amount of data 32bit words which follow, CC is the command byte. When a command has been completed by the other device, the original command byte (CC) is returned, masked with the complete command (0x80).
4. For a Mystery Gift the GBA asks the adapter to search for a host. The spoofer has no radio, so it answers as if a distribution station was in range, and then sends the Wonder Card and the script that the delivery man runs.
5. For a trade the spoofer appears in the Union Room as another trainer with a Pokemon on the Trading Board, and runs the same trade the game runs between two real players.

The Wonder Cards, the scripts and the Pokemon are all built by the companion on the PC. The firmware only stores the bytes and sends them when the game asks for them, so adding a new event does not need a firmware change.

The full list of adapter commands is in Afska's docs (see credits) and in adapter_protocol.h. The rest of the detail is in the comments in the source, this is where to look:

| File | What it does |
| :--- | :---: |
| adapter.c, adapter_protocol.h | The wireless adapter itself, the login, the commands and the replies |
| link_port.c | The interrupts on the link cable, the reset pulse, the handshake between words and the clock changing hands |
| spi1_slave.c | SPI1 as a slave, receiving the words the GBA clocks |
| bitbang_master.c | Clocks words out to the GBA while the spoofer has the clock |
| link_pins.h | The link pins, as direct register writes |
| station.c | The pretend distribution station, the beacons, the join and the Mystery Gift server |
| trade_board.c | The Union Room trade |
| gifts.c | The Mystery Gift client scripts |
| console_commands.c | The lines the companion sends over the COM port |
| usb_console.c | The USB-C COM port |
| hal_entry.c | The main loop |

## Credits

- GBA Link cable wiring diagram by @copyrat90 and Corwin: https://github.com/copyrat90/gba-pico-gamepad https://blog.kuiper.dev/gba-wireless-adapter
- Wireless adapter docs by @Afska: https://github.com/afska/gba-link-connection/blob/master/docs/wireless_adapter.md
- Firered sourcecode by @pret, also used for the companion's Pokemon data: https://github.com/pret/pokefirered
- .pk3 file format and the test Pokemon by PKHeX (@kwsch): https://github.com/kwsch/PKHeX
- Gen 3 Pokemon data structure by Bulbapedia: https://bulbapedia.bulbagarden.net/wiki/Pok%C3%A9mon_data_substructures_(Generation_III)
