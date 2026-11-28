#!/usr/bin/env python3
"""Orbital lifetimes by orbit averaging, as a check on the propagator of include/abep that shares no code with it.

The densities are read from data/ecss_e_st_10_04c_table_g4.txt, interpolated by a monotone cubic (Fritsch and Carlson) of
ln(rho) written here, and extended above the top row by the exponential of the last interval. The orbit is advanced by the
drag equations averaged over one revolution (Gauss's equations for the semi-major axis and the semi-latus rectum, which
have no singularity at e = 0), the average taken by quadrature over the eccentric anomaly, with air that turns with the
Earth, the altitude above the WGS 84 ellipsoid at every point of the orbit, and the secular J2 turning of the perigee.
J2's short-period terms are left out, so an initial orbit given as an osculating one is not quite the same orbit here as in
a propagation with J2: expect a few per cent, not agreement to the last digit. Standard library only.

    python tools/verification/lifetime_orbit_average.py            # the historical satellites of cases 41 and 42
"""

import math
import pathlib
import sys

MU = 3.986004418e14           # m^3/s^2, WGS 84 (docs/CONSTANTS.md)
RE = 6378137.0                # m
F = 1.0 / 298.257223563
J2 = 1.08262982e-3
OMEGA_E = 7.292115e-5         # rad/s
DATA = pathlib.Path(__file__).resolve().parents[2] / "data" / "ecss_e_st_10_04c_table_g4.txt"
PROFILES = ("low", "moderate", "high", "high short term")


def read_table(column):
    rows = []
    for line in DATA.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if parts and not line.startswith("#"):
            rows.append((float(parts[0]) * 1000.0, float(parts[1 + column])))
    return rows


class Density:
    def __init__(self, rows):
        self.h = [r[0] for r in rows]
        self.y = [math.log(r[1]) for r in rows]
        n = len(rows)
        w = [self.h[k + 1] - self.h[k] for k in range(n - 1)]
        d = [(self.y[k + 1] - self.y[k]) / w[k] for k in range(n - 1)]
        m = [0.0] * n
        for k in range(1, n - 1):
            if d[k - 1] * d[k] > 0.0:
                w1, w2 = 2.0 * w[k] + w[k - 1], w[k] + 2.0 * w[k - 1]
                m[k] = (w1 + w2) / (w1 / d[k - 1] + w2 / d[k])
        for end, near, far in ((0, 0, 1), (n - 1, n - 2, n - 3)):
            s = ((2.0 * w[near] + w[far]) * d[near] - w[near] * d[far]) / (w[near] + w[far])
            if s * d[near] <= 0.0:
                s = 0.0
            elif d[near] * d[far] <= 0.0 and abs(s) > 3.0 * abs(d[near]):
                s = 3.0 * d[near]
            m[end] = s
        self.m = m
        self.scale_top = (self.h[-1] - self.h[-2]) / (self.y[-2] - self.y[-1])

    def __call__(self, altitude):
        if altitude >= self.h[-1]:
            return math.exp(self.y[-1] - (altitude - self.h[-1]) / self.scale_top)
        altitude = max(altitude, self.h[0])  # only the last moments of a decay reach below the table
        lo, hi = 0, len(self.h) - 1
        while hi - lo > 1:
            mid = (lo + hi) // 2
            lo, hi = (mid, hi) if self.h[mid] <= altitude else (lo, mid)
        width = self.h[hi] - self.h[lo]
        t = (altitude - self.h[lo]) / width
        return math.exp((2 * t**3 - 3 * t**2 + 1) * self.y[lo] + (t**3 - 2 * t**2 + t) * width * self.m[lo]
                        + (3 * t**2 - 2 * t**3) * self.y[hi] + (t**3 - t**2) * width * self.m[hi])


def ellipsoid_radius(sin_lat):
    b = RE * (1.0 - F)
    return RE * b / math.sqrt(b * b * (1.0 - sin_lat**2) + RE**2 * sin_lat**2)


def averaged_rates(a, p, inc, argp, drag, rho, n_points):
    """The time averages of da/dt and dp/dt over one revolution, and the lowest altitude on it."""
    e = math.sqrt(max(0.0, 1.0 - p / a))
    root = math.sqrt(max(0.0, 1.0 - e * e))
    ci, si = math.cos(inc), math.sin(inc)
    cw, sw = math.cos(argp), math.sin(argp)
    speed_scale = math.sqrt(MU / p)
    sum_a = sum_p = 0.0
    lowest = 1.0e30
    for k in range(n_points):
        ecc_anomaly = 2.0 * math.pi * k / n_points
        c, s = math.cos(ecc_anomaly), math.sin(ecc_anomaly)
        r = a * (1.0 - e * c)
        cnu, snu = (c - e) / (1.0 - e * c), root * s / (1.0 - e * c)
        # in the orbit plane, x towards the ascending node
        xo, yo = r * (cnu * cw - snu * sw), r * (snu * cw + cnu * sw)
        vxp, vyp = -speed_scale * snu, speed_scale * (e + cnu)
        vxo, vyo = vxp * cw - vyp * sw, vxp * sw + vyp * cw
        pos = (xo, yo * ci, yo * si)
        vel = (vxo, vyo * ci, vyo * si)
        altitude = r - ellipsoid_radius(pos[2] / r)
        lowest = min(lowest, altitude)
        rel = (vel[0] + OMEGA_E * pos[1], vel[1] - OMEGA_E * pos[0], vel[2])
        q = -0.5 * rho(altitude) * drag * math.sqrt(sum(x * x for x in rel))
        acc = (q * rel[0], q * rel[1], q * rel[2])
        power = sum(acc[i] * vel[i] for i in range(3))
        h = (pos[1] * vel[2] - pos[2] * vel[1], pos[2] * vel[0] - pos[0] * vel[2], pos[0] * vel[1] - pos[1] * vel[0])
        torque = (pos[1] * acc[2] - pos[2] * acc[1], pos[2] * acc[0] - pos[0] * acc[2], pos[0] * acc[1] - pos[1] * acc[0])
        weight = 1.0 - e * c  # dt = (1 - e cos E) / n dE
        sum_a += weight * 2.0 * a * a / MU * power
        sum_p += weight * 2.0 / MU * sum(h[i] * torque[i] for i in range(3))
    return sum_a / n_points, sum_p / n_points, lowest


def lifetime_days(perigee_km, apogee_km, inc_deg, argp_deg, drag, rho, end_km=120.0, max_days=40.0 * 365.25, j2=True):
    rp, ra = RE + perigee_km * 1000.0, RE + apogee_km * 1000.0
    a = 0.5 * (rp + ra)
    p = 2.0 * rp * ra / (rp + ra)
    inc, argp = math.radians(inc_deg), math.radians(argp_deg)
    t = 0.0
    while t < max_days * 86400.0:
        e = math.sqrt(max(0.0, 1.0 - p / a))
        n_points = 180 if a * e < 400.0e3 else 720
        da, dp, lowest = averaged_rates(a, p, inc, argp, drag, rho, n_points)
        if lowest < end_km * 1000.0:
            return t / 86400.0
        turn = 0.75 * J2 * math.sqrt(MU / a**3) * (RE / p)**2 * (5.0 * math.cos(inc)**2 - 1.0) if j2 else 0.0
        step = min(5.0 * 86400.0, 2000.0 / max(abs(da), 1.0e-30), math.radians(3.0) / max(abs(turn), 1.0e-30))
        # midpoint rule
        da2, dp2, _ = averaged_rates(a + 0.5 * step * da, p + 0.5 * step * dp, inc, argp + 0.5 * step * turn, drag, rho,
                                     n_points)
        a += step * da2
        p = min(p + step * dp2, a)
        argp += step * turn
        t += step
    return float("inf")


SPUTNIK_DRAG = 2.2 * math.pi * 0.29**2 / 83.6                     # a sphere 58 cm across, 83.6 kg
EXPLORER_DRAG = 2.2 * (math.pi * 0.152 * 2.03 + 2.0 * math.pi * 0.076**2) / 4.0 / 13.97
EXPLORER_NASA_DRAG = 2.2 * (math.pi * 0.159 * 2.03 + 2.0 * math.pi * 0.0795**2) / 4.0 / 14.0


def main():
    densities = {name: Density(read_table(i)) for i, name in enumerate(PROFILES)}
    print("Cd A / m, m^2/kg: Sputnik 1 %.5f, Explorer 1 %.5f (NASA's inputs %.5f)"
          % (SPUTNIK_DRAG, EXPLORER_DRAG, EXPLORER_NASA_DRAG))
    print("Sputnik 1, 215 x 939 km, 65.10 deg, to 120 km: days (published 92)")
    for argp in (0.0, 90.0):
        for name in PROFILES:
            print("  perigee at argument %2.0f deg, %-16s %8.1f" %
                  (argp, name, lifetime_days(215, 939, 65.10, argp, SPUTNIK_DRAG, densities[name])))
        sys.stdout.flush()
    print("Explorer 1, years to 120 km (published 12.2)")
    for label, orbit, drag in (("358 x 2550 km", (358, 2550), EXPLORER_DRAG), ("NASA 354 x 2515 km", (354, 2515), EXPLORER_NASA_DRAG)):
        for name in PROFILES:
            days = lifetime_days(orbit[0], orbit[1], 33.24, 0.0, drag, densities[name])
            print("  %-20s %-16s %8.2f" % (label, name, days / 365.25))
            sys.stdout.flush()


if __name__ == "__main__":
    main()
