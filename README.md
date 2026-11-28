# ABEP: Ion Thrusters Simulator

**An open, deterministic simulator for one question: how much power must an air-breathing electric thruster have to hold a satellite's altitude in low Earth orbit?**

**Status: version 0.2.0.** It adds to 0.1.0 the atmosphere at low, moderate and high solar activity, eccentric orbits and orbital lifetimes. The orbit propagator (two-body gravity plus J2), drag, and the density of the 1976 US Standard Atmosphere from 100 to 1000 km are written and tested against known answers. The atmosphere is the printed table, read from the report and checked several ways ([`docs/ATMOSPHERE.md`](docs/ATMOSPHERE.md)). The ABEP thrust model (limited by power or by the intake), the eclipse and solar-power model and an ideal battery are written too, and the drag and intake mass flow agree with a published paper's curves to within 1% ([`docs/ABEP_MODEL.md`](docs/ABEP_MODEL.md)). The flight state machine (SAFE, CHARGE, COAST, THRUST, FAULT) is written and tested too, with a thruster temperature and a mission run that drives it through the orbit, power and thermal models ([`docs/FLIGHT_MODES.md`](docs/FLIGHT_MODES.md)); its thresholds are operating policy and its thermal numbers are assumptions. The CSV output, the two summary outputs (the time to decay with the thruster off, and the power to hold the altitude) and a command-line program, `abep_run`, that writes them are written and tested too ([`docs/OUTPUT.md`](docs/OUTPUT.md)), and so is a Python module (pybind11) that runs the same simulation and returns the results as plain dicts and lists, tested on Linux only. A small Godot program, [`viewer/`](viewer/), plays the CSV files back as an orbit with the flight mode, the eclipses and the numbers of the moment; it is optional, and tested by hand, not in the CI. The model has been compared with published results: it agrees with the curves of Romano et al. (2018), with ESA's figures for GOCE and with two design points quoted in Romano et al.'s review, and it does not reproduce the powers quoted for one concept study (JAXA's), which is recorded as an open finding. A second program, `abep_sweep`, runs the mission over a grid of settings and writes one row of results for each ([`docs/SWEEPS.md`](docs/SWEEPS.md)), and the limits of the model are written out in [`docs/LIMITATIONS.md`](docs/LIMITATIONS.md). Four more atmospheres, for low, moderate and high solar activity (from ECSS-E-ST-10-04C), can be chosen with a setting, and the atmosphere can be swept, so that a result can be given as a bracket ([`docs/ATMOSPHERE.md`](docs/ATMOSPHERE.md)). The same drag also answers how long an orbit lasts with nothing holding it, circular or eccentric: orbital lifetimes, checked against orbit-averaged theory and two satellites of 1957 and 1958, one of which lies outside the model's bracket ([`docs/LIFETIME.md`](docs/LIFETIME.md)). See [`docs/SPEC.md`](docs/SPEC.md) for what the simulator does and [`docs/VALIDATION.md`](docs/VALIDATION.md) for what has and has not been checked, including the failed first attempts. A short technical note on version 0.1.0, [`docs/TECHNICAL_NOTE.pdf`](docs/TECHNICAL_NOTE.pdf), is the place to start.

**Download (Windows):** the orbit view and `abep_run`, ready to run without building anything, on [itch.io](https://overby-industries.itch.io/ion-propulsion-simulator).

## What it does

Given a satellite's mass, frontal area and drag coefficient, an orbit, a solar-power budget and an assumed thrust density, the simulator propagates the orbit (two-body gravity plus J2) through a standard atmosphere, applies drag and thrust, and reports net drag, altitude over time and thruster duty cycle, including eclipses. With the thruster off it gives the orbit's lifetime, from a circular or an eccentric orbit ([`docs/LIFETIME.md`](docs/LIFETIME.md)). Results come out as CSV (`abep_run`, below) or, from Python, as dicts and lists ([`docs/OUTPUT.md`](docs/OUTPUT.md)). An optional orbit view ([`viewer/`](viewer/), in Godot) plays the files back as a picture.

## Limits

- **It does not predict thruster performance.** Thrust here is a parameter: power times an assumed thrust density, limited by an assumed intake capture. Real intake efficiency is unproven, and, to our knowledge, ground tests have not yet shown net positive thrust. Read the outputs as sensitivities ("if the thrust density were X, the duty cycle would be Y"), never as evidence that a thruster will work.
- **Fixed atmospheres.** By default the density is the 1976 US Standard Atmosphere, a single profile for moderate solar activity. Four profiles for low, moderate and high solar activity can be chosen with `atmosphere=1` to `4`; they differ by a factor of 5 at 250 km and 8 at 300 km between the low and the high. Real density also varies with latitude, local time and season, which none of them models, so absolute decay times and lifetimes are only indicative.
- **Simplified dynamics.** Gravity is a point mass plus J2 (no higher harmonics), with a fixed frontal area, no attitude dynamics, no third bodies, no solar radiation pressure.
- **Early.** Until [`docs/VALIDATION.md`](docs/VALIDATION.md) says a case is done, treat that part of the model as unchecked.

The long version of these limits, with what has been checked against each, is in [`docs/LIMITATIONS.md`](docs/LIMITATIONS.md).

## Build and test

C++17 and CMake 3.16 or newer. No other dependency.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Run a mission and write its results as CSV (the defaults are illustrative, not data about any real satellite; `--help` lists every setting):

```bash
./build/abep_run altitude_km=300 mass_kg=150 duration_days=3 out=my_run
```

That writes `samples.csv`, `orbits.csv` and `summary.csv` into `my_run/`; the columns, and how the time to decay and the power to hold the altitude are defined, are in [`docs/OUTPUT.md`](docs/OUTPUT.md). `abep_run --ask` asks for the altitude, the mass and a few more settings instead, and `--view` plays the run in the orbit view when it is done (the Windows download keeps the orbit view next to `abep_run.exe`; elsewhere `ABEP_VIEWER` names it).

To watch a run, play the folder back in the orbit view (Godot 4.6; [`viewer/README.md`](viewer/README.md) says how it works and what it assumes):

```bash
godot --path viewer -- my_run
```

![The orbit view playing the bundled sample: a satellite thrusting in sunlight](docs/orbit_view.jpg)

Its **Run...** button opens a window with a few fields (the altitude, the mass, the atmosphere...), runs `abep_run` with them, and plays the result:

![The Run window of the orbit view after a run of a 150 kg satellite at 300 km: the fields, and abep_run's own summary of the run, which is also in the panel at the top left](docs/orbit_view_run.jpg)

To see how the power to hold the altitude depends on the orbit and the thruster, sweep settings and write one row of results per point ([`docs/SWEEPS.md`](docs/SWEEPS.md) has the columns and two worked tables):

```bash
./build/abep_sweep altitude_km=160:300:8 thrust_density_mn_per_kw=10,12,14 out=hold_power.csv
```

The atmosphere is a setting too, so a sweep can give a bracket and not one number: `atmosphere=0:4:5` runs the 1976 standard and the four solar-activity profiles ([`docs/ATMOSPHERE.md`](docs/ATMOSPHERE.md)):

```bash
./build/abep_sweep altitude_km=160,200,250,300 atmosphere=0:4:5 out=bracket.csv
```

How long does an orbit last with nothing holding it? The thruster-off run gives the lifetime, here of a 150 kg object from a 300 x 1200 km orbit in the low solar-activity profile, down to 120 km ([`docs/LIFETIME.md`](docs/LIFETIME.md) says how far to trust it):

```bash
./build/abep_run altitude_km=300 apogee_altitude_km=1200 mass_kg=150 atmosphere=1 decay_altitude_km=120 decay_max_years=25 duration_days=0.01
```

## Roadmap to v0.1

1. Scope, repository and specification *(done)*
2. Core physics: a two-body plus J2 orbit propagator, a standard-atmosphere density model and drag, tested against known answers *(done: propagator, J2, drag and the 1976 standard-atmosphere table)*
3. ABEP model: thrust from power and thrust density, limited by intake capture, with solar power and eclipse *(done, and checked against a published drag curve; the exhaust velocity and the ram-drag question are open, see [`docs/ABEP_MODEL.md`](docs/ABEP_MODEL.md))*
4. A deterministic flight state machine: SAFE, CHARGE, COAST, THRUST, FAULT *(done, with a mission run that couples it to the orbit, power and thermal models, see [`docs/FLIGHT_MODES.md`](docs/FLIGHT_MODES.md))*
5. CSV output and Python bindings; an optional orbit view that must not delay the core *(the CSV output, the two summary outputs, `abep_run` and the Python module are done, see [`docs/OUTPUT.md`](docs/OUTPUT.md); the module is tested on Linux only, the orbit view is in [`viewer/`](viewer/), tested by hand and not in the CI)*
6. Validation against at least three published results, a limitations write-up, parameter sweeps *(done: the model agrees with the curves of Romano et al., with ESA's GOCE figures and with design points quoted in Romano et al.'s review, and does not reproduce one quoted study, see [`docs/VALIDATION.md`](docs/VALIDATION.md), cases 25 to 28 and finding 23; [`docs/LIMITATIONS.md`](docs/LIMITATIONS.md); `abep_sweep`, [`docs/SWEEPS.md`](docs/SWEEPS.md))*
7. The v0.1 release, with a short technical note and a walkthrough video *(v0.1.0, see [`CHANGELOG.md`](CHANGELOG.md); the technical note is [`docs/TECHNICAL_NOTE.md`](docs/TECHNICAL_NOTE.md) and its [PDF](docs/TECHNICAL_NOTE.pdf); the walkthrough video is still to do)*
8. A retrospective, and a choice of the next module *(done: module two, below)*

After v0.1, module two *(done, in 0.2.0)*: the atmosphere at low, moderate and high solar activity (`atmosphere=1` to `4`, [`docs/ATMOSPHERE.md`](docs/ATMOSPHERE.md)), and the orbital lifetime of debris-like objects ([`docs/LIFETIME.md`](docs/LIFETIME.md)).

## Part of Overby Industries

This repository is one of the software-first projects described in the [Overby Industries profile](https://github.com/Overby-Industries). The propulsion concept it examines is described in [`power-and-propulsion`](https://github.com/Overby-Industries/power-and-propulsion) and in the papers in [`whitepapers`](https://github.com/Overby-Industries/whitepapers).

## Contributing

See [`CONTRIBUTING.md`](CONTRIBUTING.md) and [`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md). The most useful contributions right now are sources: a published thrust-density figure, a published drag-versus-altitude curve, a second reading of the atmosphere tables against their reports (the 1976 standard's and the ECSS standard's), a citable source for how density varies with latitude and local time, the lifetime of a well-measured object with its mass, shape and orbit, or a critique of the model assumptions in the spec.

## License

[Apache 2.0](LICENSE).
