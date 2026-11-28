# Changelog

What changed in each release. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Before 1.0 the settings, the CSV columns and the C++ interfaces may change in any release.

## 0.2.0 (2026-11-28)

Module two: the atmosphere at low, moderate and high solar activity, so that an answer can be a bracket and not one number, and orbital lifetimes, the time an orbit lasts with nothing holding it.

### Added

- **Orbital lifetimes** ([LIFETIME.md](docs/LIFETIME.md)). Two new settings make an orbit eccentric: `apogee_altitude_km` and `arg_perigee_deg`; the run starts at the perigee. An eccentric run flies its atmosphere with an exponential tail above the table's top. The summary and the sweeps give the lifetime in years too. Checked against King-Hele's integrals and an independent orbit-averaged estimate (`tools/verification/lifetime_orbit_average.py`) to 0.05% or better, with the time step measured (10 s; at 30 s a 10-year life comes out two months short, at 60 s three and a half years). Of two historical satellites, Explorer 1's life lies inside the model's bracket and Sputnik 1's does not (finding 32).
- Validation cases 36 to 45 and findings 31 to 33 ([VALIDATION.md](docs/VALIDATION.md)).
- **Four solar-activity atmospheres** from ECSS-E-ST-10-04C Annex G (the JB-2006 total density, 100 to 900 km, for low, moderate, high long-term and high short-term activity), chosen with the new `atmosphere` setting: 0 is the 1976 standard, the default, and 1 to 4 are the new ones. With the two orbit settings above there are 39 settings now. The data are in `data/ecss_e_st_10_04c_*.txt`, `tools/ecss_table.py` checks them and generates the header, and [ATMOSPHERE.md](docs/ATMOSPHERE.md) says where they come from and what they cannot tell you.
- **A monotone cubic interpolation** option for `DensityTable`, used by the 20 km rows of the new tables. The 1976 table keeps its log-linear rule, so every earlier result is unchanged.
- **`abep_sweep` can sweep the atmosphere** (`atmosphere=0:4:5`), and `write_sweep_csv` has a form without a table for it ([SWEEPS.md](docs/SWEEPS.md)).
- Validation cases 30 to 35 and findings 25 to 30 ([VALIDATION.md](docs/VALIDATION.md)).
- **A Run window in the orbit view.** **Run...** opens a window with the altitude, the mass, the frontal area, the thrust per power, the atmosphere and the length of the run, and a box for any other setting as `name=value`. **Run** starts `abep_run` (next to the viewer, in `build/`, or named by `ABEP_RUN`) as a process of its own, and plays the result from its start; the window shows `abep_run`'s own summary, or its own words when it refuses a setting, and **Stop** ends a run that takes long. `ABEPOrbitView -- altitude_km=300 mass_kg=150` does the same from the command line (`--then-quit` leaves when it is done). A test runs the window headless against a real `abep_run`, and the release script runs the exported viewer the same way ([viewer/README.md](viewer/README.md)).
- **`abep_run` asks, and starts the orbit view.** `abep_run --ask` asks for the altitude, the mass, the frontal area, the thrust per power, the atmosphere and the length of the run, one at a time, and takes any other setting as `name=value`; when the run is done it offers to show it in the orbit view, and `--view` does so without asking. The orbit view is `ABEPOrbitView.exe` next to `abep_run.exe` (where the Windows download keeps it) or the program that `ABEP_VIEWER` names ([OUTPUT.md](docs/OUTPUT.md)). A test feeds it answers on its standard input and checks what it starts (`tests/abep_run_ask.cmake`).

### Fixed

- **A satellite above the density table was reported as decayed** (finding 31). A circular orbit at or above the top of its table, or one that left through the top, was given a decay time: at 950 km in the ECSS low profile "0.0 days", and from about 890 km (ECSS) or 990 km (the 1976 standard) it could look like days. Version 0.1.0 (the 1976 standard) and the Windows download 0.1.0-93d23af have this fault. Such a run is no longer a decay: `summary.csv` and the sweeps have a `decay_above_table` column, and `abep_run` and the orbit view say that the model has no air there.
- The orbit view showed the time simulated as the "decay with the thruster off" when nothing had decayed; it now says "not in N days".

### Changed

- `summary.csv` has two new rows, `decay_time_years` and `decay_above_table`, and `abep_sweep` two new columns of the same names.
- `abep_run.exe`, started by a double-click on Windows, asks its questions (`--ask`, above) and waits for Enter before its console window closes (the window used to flash by); from a command prompt or a script it neither asks nor waits, as before.
- `simulate(settings)` takes the atmosphere from the setting; `simulate(settings, table)` is as it was. `abep_run` names the atmosphere in its first line when it is not the default.

### Checked

- 6,714 automated checks and 12 `ctest` tests (11 without the Python module). The final tree is built 50 ways, with GCC 16.2, GCC 13.4, Clang 21.1 and MSVC (`/W4`), with no warnings (finding 33).
- 34 defects injected one at a time into the lifetime code, all caught after one test was made sharper; the 30 of the atmosphere code were caught too (finding 30).
- The orbit view's three tests, 182 checks, run by hand with Godot 4.6.3.

### Known limits

- Each profile is an average over the equator, the day and the seasons, and JB-2006 is valid from 120 km. The standard is copyright ESA for the members of ECSS; the numbers are reproduced with attribution and no licence for reuse was found in it.
- A lifetime flies one fixed profile for its whole length, with an assumed cross-section and drag coefficient, and without solar radiation pressure, the Sun's or the Moon's pull ([LIMITATIONS.md](docs/LIMITATIONS.md#orbital-lifetimes)). Sputnik 1's 92 days come out as 132 even at high short-term activity (finding 32).
- ESA's decay rate for GOCE lies between the low and the moderate profile's, and the low one misses the factor of 2 written for it, by 0.5% (finding 25).
- The profiles do not explain the JAXA gap (finding 28).

## 0.1.0 (2026-11-22)

The first release. The simulator answers one question: how much electrical power an air-breathing electric thruster needs to hold a satellite's altitude in low Earth orbit, *if* it makes a given thrust per watt and its intake catches a given share of the air. It is a sensitivity tool, not a thruster model.

### Added

- **Orbit and drag.** A two-body plus J2 propagator (fixed-step RK4, deterministic), the altitude above the WGS 84 ellipsoid, drag against air that turns with the Earth, and the density of the 1976 US Standard Atmosphere from 100 to 1000 km, read from the printed table and checked ([ATMOSPHERE.md](docs/ATMOSPHERE.md)).
- **The ABEP model.** Thrust limited by power or by the intake, an eclipse model, a solar array and an ideal battery ([ABEP_MODEL.md](docs/ABEP_MODEL.md)).
- **A flight state machine** (SAFE, CHARGE, COAST, THRUST, FAULT) with a thruster thermal node, and a mission run that drives them through the orbit ([FLIGHT_MODES.md](docs/FLIGHT_MODES.md)).
- **Output.** CSV files of samples, orbits and a summary; two summaries (the time to decay with the thruster off, and the power to hold the altitude); the `abep_run` program; and a Python module (pybind11) that returns the same results as lists ([OUTPUT.md](docs/OUTPUT.md)).
- **Parameter sweeps.** `abep_sweep` runs the mission over a grid of settings and writes one row of results per point ([SWEEPS.md](docs/SWEEPS.md)).
- **An orbit view** in Godot 4.6 that plays the CSV files back ([viewer/](viewer/)), and a Windows download of it with `abep_run` on [itch.io](https://overby-industries.itch.io/ion-propulsion-simulator).
- **Validation.** Checks against analytic answers and against published results, 34 cases and 24 findings, failed first attempts included ([VALIDATION.md](docs/VALIDATION.md)); and the limits of the model written out ([LIMITATIONS.md](docs/LIMITATIONS.md)).
- **A technical note**, six pages: [TECHNICAL_NOTE.md](docs/TECHNICAL_NOTE.md) and its [PDF](docs/TECHNICAL_NOTE.pdf).

### Checked

- 5,158 automated checks, with GCC 16.2, GCC 13.4, Clang 21.1 and MSVC (`/W4`), 50 builds of the final tree in all, with no warnings.
- 105 defects injected one at a time into the flight, mission, output, position and sweep code; all caught.
- The drag and the intake mass flow agree with the curves of Romano et al. (2018) to within 0.6% and 0.3%, in the paper's atmosphere. GOCE's drag lies inside the thrust range ESA gives, and its unpowered decay near 280 km is 1.47 times ESA's figure.

### Known limits and open findings

- **One comparison fails.** The powers quoted for a JAXA concept (470 W at 180 km, 3.3 kW at 140 km) are not reproduced: the model needs 7 to 10 times as much, for a reason that cannot be settled from a secondary source (VALIDATION, finding 23).
- Thrust is a parameter. Ram drag, the intake's physics and a range for the exhaust velocity are not modelled or not sourced.
- One fixed atmosphere (the 1976 standard); density at low and high solar activity is not modelled.
- Most published numbers used are second-hand. The WGS 84 constants were confirmed from secondary sources.
- The Python module is tested on Linux only, and the orbit view is tested by hand, not in the CI.
