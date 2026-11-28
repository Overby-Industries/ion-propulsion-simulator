# Orbital lifetime

How long an object in low Earth orbit stays up with nothing holding it, if the air is as thick as a chosen profile says. It is the question the [space-reclamation](https://github.com/Overby-Industries/space-reclamation) work starts from: which objects come down by themselves, and how soon, and so which are worth a reclamation craft's push. Its `tools/lifetime.py` runs this model over the entries of its debris registry. It was added in version 0.2.0.

**A lifetime here is a sensitivity, not a forecast.** One fixed atmosphere is flown for the whole life, and the object's cross-section and drag coefficient are assumptions. Give a bracket, the low and a high profile, and read [How far to trust it](#how-far-to-trust-it) before quoting a number.

## Run it

A lifetime is the decay run that `abep_run` already does with the thruster off. Set the orbit, the object, the atmosphere and where it ends; `duration_days=0.01` keeps the other run, with the thruster on, short:

```bash
./build/abep_run altitude_km=500 mass_kg=150 frontal_area_m2=1 atmosphere=2 decay_altitude_km=120 decay_max_years=25 duration_days=0.01
```

An eccentric orbit takes its apogee too. `altitude_km` is then the perigee, where the run starts, and `arg_perigee_deg` turns the perigee within the orbit plane:

```bash
./build/abep_run altitude_km=300 apogee_altitude_km=1200 arg_perigee_deg=90 inclination_deg=82 mass_kg=1000 frontal_area_m2=3 atmosphere=1 decay_altitude_km=120 decay_max_years=25 duration_days=0.01
```

The answer is in the printed line and in `summary.csv` ([OUTPUT.md](OUTPUT.md)):

| Row | Meaning |
|---|---|
| `decayed` | 1 if it came down to the decay altitude within `decay_max_years` |
| `decay_time_days`, `decay_time_years` | the lifetime; if `decayed` is 0, the time simulated (years of 365.25 days) |
| `decay_above_table` | 1 if it was above the density table's top (circular orbits only): not decayed, and no lifetime to give |

A table over many orbits, objects and atmospheres is a sweep ([SWEEPS.md](SWEEPS.md)). Every point needs an apogee at or above its perigee:

```bash
./build/abep_sweep altitude_km=300:500:3 apogee_altitude_km=500,1000 atmosphere=1:3:3 mass_kg=150 duration_days=0.01 decay_altitude_km=120 decay_max_years=25 out=lifetimes.csv
```

**Disposal limits to compare with.** ESA's page on its [Zero Debris approach](https://www.esa.int/Space_Safety/Clean_Space/ESA_s_Zero_Debris_approach) says that current debris mitigation guidelines keep a satellite or rocket body in low Earth orbit no longer than 25 years after its end of life, and its page on [mitigating space debris](https://www.esa.int/Space_Safety/Space_Debris/Mitigating_space_debris_generation) says that ESA's own limit for its new missions is five years, in force since November 2023. The IADC guideline document itself was not read. Both limits are about disposal after a mission: for an object already in orbit, "within 25 years by drag alone" is a comparison, not a statement of compliance.

## What is computed

- **The orbit.** Circular, or eccentric from its perigee (`eccentric_orbit_state()`): the perigee and apogee altitudes above the equatorial radius, the inclination, the node and the argument of perigee. It is taken as the osculating orbit at the start.
- **The motion.** Two-body gravity and J2, fixed-step RK4 at `step_s` (10 s by default), with drag `1/2 rho v^2 C_D A` against air that turns with the Earth, at the altitude above the WGS 84 ellipsoid. The thruster is off, so power, eclipses and the battery make no difference.
- **The air.** One of the five profiles (`atmosphere=0` to `4`, [ATMOSPHERE.md](ATMOSPHERE.md)). An eccentric orbit may climb above the table's top (900 km, or 1000 km for the 1976 standard) and flies it with an exponential tail, which is an assumption. A circular orbit above the top has no air in the model: `decay_above_table` says so.
- **The end.** The first step that starts below `decay_altitude_km`. Use 120 km, the lowest altitude at which the ECSS model (JB-2006) is stated to be valid; from there an object is down within a day or so. 0 means the table's lower edge, 100 km.
- **Not computed.** The power to hold the altitude, for an eccentric orbit: drag acts mostly at the perigee, and one power held all round would not keep the orbit's shape.

## The time step

Runge-Kutta loses a little energy at every step, which acts like drag. Over years it matters, and more at a longer step (case 40; the commands are [below](#reproducing-cases-40-and-42)):

| Step | Circular 600 km, moderate | 300 x 1500 km, moderate |
|---:|---:|---:|
| 60 s | 2353.5 days (35% short) | 903.0 days (12% short) |
| 30 s | 3553.9 days (1.8% short) | 1019.33 days (0.4% short) |
| 10 s | 3620.38 days | 1023.82 days |
| 5 s | 3620.65 days | 1023.84 days |

10 s, the default, agrees with 5 s to 0.01%: use it. With drag off it drifts under 0.2 m in 1000 orbits. A step costs about 0.2 microseconds on the PC this was written on, so 25 years takes about 15 s, and most of the time of a sweep over objects that stay up.

## How far to trust it

The propagation agrees with answers that do not use it:

| Check | Result |
|---|---|
| One revolution of eccentric decay (e from 0.01 to 0.5) against King-Hele's integral | within 0.05% (case 37) |
| A whole 32-day eccentric life, climbing above the table, against the averaged equations | 0.04% (case 44) |
| Sputnik 1's four to eight months against an independent orbit-averaged estimate, J2 off in both | 0.04% (case 41) |
| A nearly circular orbit against the circular-orbit decay equation | 0.085% (case 38) |

What that says is that the model's drag is integrated correctly. How good the answer is depends on the air and the object, and two historical satellites show it:

- **Explorer 1** (358 x 2550 km, 1958 to 1970) lasted 12.2 years. The model says over 60 years in the low profile, 9.9 in the moderate, 3.9 in the high long-term and 2.7 in the high short-term one. The real life lies inside the bracket from low to high, which is very wide: no single profile follows a solar cycle (case 42).
- **Sputnik 1** (215 x 939 km, 1957 to 1958) lasted 92 days. The model keeps it up 249 days in the moderate profile and 132 even in the high short-term one: outside the band written for it (case 41, finding 32). The sources read do not settle why (its antennas, its exact orbit, the air of that autumn).

The long list of limits is in [LIMITATIONS.md](LIMITATIONS.md#orbital-lifetimes): one profile for a whole life, a guessed cross-section and drag coefficient, no solar radiation pressure, Sun or Moon, and a starting orbit taken as osculating.

## Reproducing cases 40 and 42

Sputnik 1 (case 41) is in the test suite (`tests/test_lifetime.cpp`). The long runs are `abep_run`'s; the lifetime is `decay_time_days` or `decay_time_years` in each folder's `summary.csv`.

Explorer 1, in the four ECSS profiles:

```bash
for a in 1 2 3 4; do ./build/abep_run altitude_km=358 apogee_altitude_km=2550 inclination_deg=33.24 mass_kg=13.97 frontal_area_m2=0.251 drag_coefficient=2.2 atmosphere=$a decay_altitude_km=120 decay_max_years=60 duration_days=0.01 out=explorer_$a; done
```

(NASA's figures, the check on the inputs: `altitude_km=354 apogee_altitude_km=2515 mass_kg=14 frontal_area_m2=0.263433`.)

The time step:

```bash
for h in 60 30 10 5; do ./build/abep_run altitude_km=600 atmosphere=2 decay_altitude_km=120 decay_max_years=40 duration_days=0.01 step_s=$h out=step_circle_$h; done
for h in 60 30 10 5; do ./build/abep_run altitude_km=300 apogee_altitude_km=1500 atmosphere=2 decay_altitude_km=120 decay_max_years=40 duration_days=0.01 step_s=$h out=step_eccentric_$h; done
```

The independent estimate (standard-library Python, about seven minutes):

```bash
python tools/verification/lifetime_orbit_average.py
```
