# INDI Alpaca Server

The INDI Alpaca Server is a bridge that allows ASCOM Alpaca clients to connect to INDI devices. It provides an Alpaca REST API server that translates Alpaca requests to INDI commands and vice versa.

## Features

- Automatic discovery of INDI devices
- Support for telescopes/mounts, cameras and focusers (with more device types planned)
- Full implementation of the Alpaca REST API
- ASCOM Alpaca Discovery Protocol support for network device discovery
- Configurable server settings

## Installation

### Dependencies

- INDI Library
- C++11 compatible compiler
- CMake
- httplib (included)

### Building

```bash
mkdir build
cd build
cmake ..
make
sudo make install
```

## Usage

Start the INDI server with your devices:

```bash
indiserver indi_simulator_telescope
```

Then start the Alpaca server:

```bash
indi_alpaca_server
```

The Alpaca server will start automatically when the driver is connected, after a configurable startup delay (default: 3 seconds). This delay allows time for the INDI server to start. Each INDI device will be made available through Alpaca as soon as it is fully initialized and its driver interface is defined. By default, the server listens on port 11111, and the discovery service listens on port 32227. You can configure these settings in the INDI control panel under the Options tab.

## Supported Devices

Currently, the following INDI device types are supported:

- Telescopes/Mounts (Alpaca `telescope`)
- Cameras (Alpaca `camera`)
- Focusers (Alpaca `focuser`)

Support for the following device types is planned:

- Filter Wheels
- Domes

An INDI device is served as one Alpaca device for each supported interface its driver reports. A mount with a focuser
port, such as OnStep, is served as an Alpaca `telescope` and an Alpaca `focuser`. Alpaca numbers devices from 0
within each device type.

### Telescopes: MoveAxis

`MoveAxis` moves the primary and secondary axes at a signed rate in degrees per second. How depends on the driver:

| Driver | `MoveAxis` | `AxisRates` |
|---|---|---|
| Has custom tracking (`TELESCOPE_TRACK_RATE` and `TRACK_CUSTOM`) | the exact rate, as a custom tracking rate: primary axis in `TRACK_RATE_RA`, secondary in `TRACK_RATE_DE` (arcsec/s) | 0 to the `TELESCOPE_TRACK_RATE` limit |
| Otherwise | `TELESCOPE_MOTION_WE` / `TELESCOPE_MOTION_NS` at the nearest `TELESCOPE_SLEW_RATE` preset | 0.00418 to 3.344 deg/s |

With custom tracking, as ASCOM specifies, tracking is suspended while an axis moves and restored when both axes are
back to 0: the tracking state, mode and custom rates the mount had before the first `MoveAxis`. `Tracking` reports
that saved state meanwhile, and `Slewing` is true. A rate that reverses an axis is sent through 0, as INDI's
telescope base class refuses to reverse a custom rate while tracking. `AbortSlew` stops the axes.

The custom rates go to the driver one update at a time. A mount on a serial line takes tens of milliseconds for each
(a Celestron about 70 ms for both axes), and a client can send `MoveAxis` much faster; queued in the driver, the
updates would keep the mount moving at old rates long after the client asked for others. The server waits 10 ms for
the other axis of the same step, so that both go in one update, and then until the driver has answered the previous
update. It sends only the latest rates, and nothing if the mount already moves at them. Stopping both axes restores
the tracking at once and drops rates not yet sent.

`MoveAxis` answers with ASCOM's error numbers: `InvalidValue` (0x401) for a rate outside `AxisRates` or a bad axis,
`NotImplemented` (0x400) for the tertiary axis (`CanMoveAxis` is false for it), and `Parked` (0x408) while the mount
is parked, as does `AbortSlew`. `Tracking` reads back a requested tracking state, or the one `MoveAxis` restores,
at once; a driver that refuses it sets it back.

On an equatorial mount the custom rates are the RA and Dec axes' rates (`TRACKRATE_SIDEREAL` on RA follows the stars,
0 stands still). Drivers that steer an Alt-Az mount's axes with custom rates, such as Celestron GPS, take the azimuth
rate in `TRACK_RATE_RA` and the altitude rate in `TRACK_RATE_DE`.

`RightAscensionRate` and `DeclinationRate`, ASCOM's offsets from sidereal tracking, are custom tracking rates too, on
an equatorial mount only: the RA axis turns at `TRACKRATE_SIDEREAL × (1 − RightAscensionRate)` arcsec/s (the offset
is in seconds of RA per sidereal second), the Dec axis at `DeclinationRate` arcsec/s. Setting one selects custom
tracking and leaves tracking on or off. On an Alt-Az mount `CanSetRightAscensionRate` and `CanSetDeclinationRate` are
false, as its custom rates are the axes' rates.

`Altitude`, `Azimuth`, `RightAscension` and `Declination` are the driver's last reported values, so they are as old
as its polling period (often 1 s). `Altitude` is from −90 to 90 degrees, also from drivers that report altitudes
below the horizon from 270 to 360. `CanSlewAltAzAsync` is false: `SlewToAltAz` and `SlewToAltAzAsync` are not
implemented. Clients that steer with `MoveAxis` from these positions, such as a tracking
loop, need a shorter `POLLING_PERIOD` on the driver.

### Focusers

Focusers are served as ASCOM Alpaca focusers (IFocuserV3), from the standard INDI focuser properties:

| Alpaca | INDI |
|---|---|
| `Absolute`, `Position`, `MaxStep` | `ABS_FOCUS_POSITION` (`Position` is not implemented on a relative focuser) |
| `Move` | `ABS_FOCUS_POSITION`, or on a relative focuser `FOCUS_MOTION` then `REL_FOCUS_POSITION` |
| `MaxIncrement` | the smaller of the `REL_FOCUS_POSITION` and `ABS_FOCUS_POSITION` maximums |
| `IsMoving` | true from `Move` until the driver reports the move done or failed |
| `Halt` | `FOCUS_ABORT_MOTION` |
| `Temperature` | `FOCUS_TEMPERATURE`, if the driver defines it |

`StepSize` and temperature compensation have no standard INDI property and are reported as not implemented. A focuser
that moves only by direction and time, without steps, cannot be moved through Alpaca.

Setting `Connected` to true connects the INDI device if it is not connected yet. Setting it to false does not
disconnect the INDI device, which may also be serving a mount or other INDI clients such as KStars/Ekos.

## Alpaca API

The server implements the ASCOM Alpaca API as defined at https://ascom-standards.org/api/

## Alpaca Discovery Protocol

The server implements the ASCOM Alpaca Discovery Protocol as defined at https://github.com/DanielVanNoord/AlpacaDiscoveryTests. This allows Alpaca clients to discover the server on the local network without knowing its IP address or port.

The discovery protocol works as follows:

1. Clients broadcast a UDP message containing "alpacadiscovery" to port 32227
2. The server responds with a JSON message containing the Alpaca API port: `{"AlpacaPort": 11111}`
3. Clients can then connect to the server using the IP address from the response and the provided port

The discovery protocol supports both IPv4 broadcast and IPv6 multicast for maximum compatibility.

### Management API

- `/management/apiversions` - Return supported API versions
- `/management/v1/description` - Return server description
- `/management/v1/configureddevices` - Return list of configured devices

### Device API

- `/api/v1/{device_type}/{device_number}/{method}` - Device-specific methods

## License

This project is licensed under the GNU General Public License v2.0.
