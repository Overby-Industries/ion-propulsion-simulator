#include "check.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "abep/atmosphere.hpp"
#include "abep/atmosphere_choice.hpp"
#include "abep/constants.hpp"
#include "abep/csv.hpp"
#include "abep/eclipse.hpp"
#include "abep/flight.hpp"
#include "abep/full_run.hpp"
#include "abep/mission.hpp"
#include "abep/orbit.hpp"
#include "abep/run_config.hpp"
#include "abep/summary.hpp"
#include "abep/sweep.hpp"
#include "abep/units.hpp"
#include "abep/vec3.hpp"

// Orbital lifetime (docs/LIFETIME.md): cases 36 to 45 of docs/VALIDATION.md, which were written there with their tolerances
// before the code they test. The time step (case 40) is also measured with abep_run, and Explorer 1 (case 42), whose twelve
// years are too long for the suite, is run with abep_run too: docs/VALIDATION.md gives the commands.

namespace {

namespace units = abep::units;
using abep::AtmosphereChoice;
using abep::constants::kEarthEquatorialRadius;
using abep::constants::kEarthGM;

constexpr double kDay = 86400.0;
const double kPi = units::kPi;

// 100 kg, 1 m^2 and Cd 2.2 unless said otherwise (Cd A / m = 0.022 m^2/kg). The thruster is not used: lifetimes are drag alone.
abep::Satellite satellite(double mass_kg = 100.0, double area_m2 = 1.0) {
    abep::Satellite s;
    s.mass_kg = mass_kg;
    s.frontal_area_m2 = area_m2;
    s.drag_coefficient = 2.2;
    s.thruster = {units::mn_per_kw_to_n_per_w(13.7), 20.0e3, 1.0, 0.46};
    s.thruster_power_w = 1000.0;
    s.array_power_w = 2000.0;
    s.bus_load_w = 300.0;
    s.safe_load_w = 100.0;
    s.battery_capacity_wh = 1000.0;
    s.battery_initial_wh = 800.0;
    s.initial_temperature_k = 300.0;
    return s;
}

double drag_factor(const abep::Satellite& s) { return s.drag_coefficient * s.frontal_area_m2 / s.mass_kg; }

// Two-body gravity and air that does not turn: what the analytic references assume.
abep::Scenario drag_only(const abep::State& initial, double duration_s, double step_s) {
    abep::Scenario sc;
    sc.initial = initial;
    sc.sun_unit = abep::sun_direction_from_ra_dec(0.0, 0.0);
    sc.duration_s = duration_s;
    sc.step_s = step_s;
    sc.include_j2 = false;
    sc.corotating_atmosphere = false;
    sc.thruster_enabled = false;
    sc.sample_every = std::numeric_limits<std::size_t>::max();
    return sc;
}

// An exactly exponential atmosphere, rho0 at h0 with scale height H, with a node every `spacing` from 100 km to `top`: the table
// interpolates exponentially between its nodes, so it reproduces this exactly.
abep::DensityTable exponential(double rho0, double h0_m, double scale_height_m, double spacing_m, double top_m) {
    std::vector<abep::DensityTable::Node> nodes;
    for (double h = 100.0e3; h <= top_m + 0.5 * spacing_m; h += spacing_m) {
        nodes.push_back({h, rho0 * std::exp(-(h - h0_m) / scale_height_m)});
    }
    return abep::DensityTable(nodes);
}

// King-Hele's integrals for one revolution of a fixed orbit in air that does not turn (cases 37 and 44): the change of the
// semi-major axis and of the eccentricity, by the trapezoidal rule over the eccentric anomaly (very accurate for a smooth
// periodic integrand). The altitude is r - Re, which is the altitude above the ellipsoid on an equatorial orbit.
struct RevolutionChange {
    double da_m;
    double de;
};

RevolutionChange per_revolution(const abep::DensityTable& table, double cda_over_m, double a, double e, int points) {
    double sum_a = 0.0;
    double sum_e = 0.0;
    for (int k = 0; k < points; ++k) {
        const double c = std::cos(2.0 * kPi * static_cast<double>(k) / static_cast<double>(points));
        const double rho = table.density(a * (1.0 - e * c) - kEarthEquatorialRadius);
        sum_a += rho * (1.0 + e * c) * std::sqrt(1.0 + e * c) / std::sqrt(1.0 - e * c);
        sum_e += rho * c * std::sqrt((1.0 + e * c) / (1.0 - e * c));
    }
    const double step = 2.0 * kPi / static_cast<double>(points);
    return {-cda_over_m * a * a * sum_a * step, -cda_over_m * a * (1.0 - e * e) * sum_e * step};
}

// The averaged equations integrated in time until the perigee is down to `end_altitude_m`: midpoint steps of as many
// revolutions as take at most 200 m off the semi-major axis (at most 100).
double averaged_lifetime_s(const abep::DensityTable& table, double cda_over_m, double a, double e, double end_altitude_m) {
    double t = 0.0;
    for (long step = 0; step < 10000000; ++step) {
        if (a * (1.0 - e) - kEarthEquatorialRadius <= end_altitude_m) return t;
        const RevolutionChange r = per_revolution(table, cda_over_m, a, e, 720);
        const double revolutions = std::min(200.0 / std::fabs(r.da_m), 100.0);
        const double a_mid = a + 0.5 * revolutions * r.da_m;
        const double e_mid = std::max(0.0, e + 0.5 * revolutions * r.de);
        const RevolutionChange m = per_revolution(table, cda_over_m, a_mid, e_mid, 720);
        t += revolutions * abep::orbital_period_two_body(a_mid);
        a += revolutions * m.da_m;
        e = std::max(0.0, e + revolutions * m.de);
    }
    return std::numeric_limits<double>::infinity();
}

struct Elements {
    double a;
    double e;
    double inclination;
    double node;
    double arg_perigee;
};

Elements elements(const abep::State& s) {
    const double r = abep::norm(s.r);
    const abep::Vec3 evec = (1.0 / kEarthGM) * ((abep::dot(s.v, s.v) - kEarthGM / r) * s.r - abep::dot(s.r, s.v) * s.v);
    const abep::Vec3 h = abep::cross(s.r, s.v);
    const abep::Vec3 node{-h.y, h.x, 0.0};
    const abep::Vec3 h_unit = (1.0 / abep::norm(h)) * h;
    return {abep::semi_major_axis(s), abep::norm(evec), abep::inclination(s), abep::raan(s),
            std::atan2(abep::dot(abep::cross(node, evec), h_unit), abep::dot(node, evec))};
}

// A density lookup behind a function pointer the compiler cannot see through, so that two lookups run the same machine code
// and their results can be compared bit for bit (finding 17 says why two inlined copies could not be).
double look_up(const abep::DensityTable& table, double altitude_m) { return table.density(altitude_m); }
double (*volatile opaque_look_up)(const abep::DensityTable&, double) = look_up;

// The satellite and orbit of a historical case, through the run settings, and its time to decay to 120 km in a profile with the
// tail, as abep_run would fly it.
abep::DecayResult historical_lifetime(const abep::RunSettings& base, AtmosphereChoice choice, double max_days) {
    abep::RunSettings s = base;
    s.atmosphere = static_cast<double>(static_cast<int>(choice));
    const abep::Mission m = abep::make_mission(s);
    return abep::time_to_decay(m.satellite, m.scenario, abep::atmosphere_table_with_tail(choice), 120.0e3, max_days * kDay);
}

std::string row(const std::vector<abep::KeyValue>& rows, const std::string& key) {
    for (const abep::KeyValue& kv : rows) {
        if (kv.key == key) return kv.value;
    }
    return "(no row)";
}

}  // namespace

void runLifetimeTests() {
    {
        TEST("case 36: an eccentric initial orbit has the perigee, apogee and angles asked for");
        struct Orbit {
            double perigee_km, apogee_km, inclination_deg, node_deg, arg_perigee_deg;
        };
        for (const Orbit o : {Orbit{215.0, 939.0, 65.1, 30.0, 40.0}, Orbit{200.0, 13356.0, 28.5, 300.0, 250.0}}) {
            const abep::State s = abep::eccentric_orbit_state(units::km_to_m(o.perigee_km), units::km_to_m(o.apogee_km),
                                                              units::deg_to_rad(o.inclination_deg), units::deg_to_rad(o.node_deg),
                                                              units::deg_to_rad(o.arg_perigee_deg));
            const double rp = kEarthEquatorialRadius + units::km_to_m(o.perigee_km);
            const double ra = kEarthEquatorialRadius + units::km_to_m(o.apogee_km);
            const double a = 0.5 * (rp + ra);
            const double e = (ra - rp) / (ra + rp);
            const double vp = std::sqrt(kEarthGM * (2.0 / rp - 1.0 / a));  // vis-viva
            const double va = std::sqrt(kEarthGM * (2.0 / ra - 1.0 / a));
            CHECK_NEAR(abep::norm(s.r), rp, 1.0e-12 * rp);
            CHECK_NEAR(abep::norm(s.v), vp, 1.0e-12 * vp);
            CHECK(std::fabs(abep::dot(s.r, s.v)) <= 1.0e-12 * abep::norm(s.r) * abep::norm(s.v));  // no radial speed
            const Elements el = elements(s);
            CHECK_NEAR(el.a, a, 1.0e-12 * a);
            CHECK_NEAR(el.e, e, 1.0e-12);
            CHECK_NEAR(el.inclination, units::deg_to_rad(o.inclination_deg), 1.0e-12);
            const double turn = 2.0 * kPi;
            CHECK_NEAR(std::remainder(el.node - units::deg_to_rad(o.node_deg), turn), 0.0, 1.0e-12);
            CHECK_NEAR(std::remainder(el.arg_perigee - units::deg_to_rad(o.arg_perigee_deg), turn), 0.0, 1.0e-12);
            // Half a period later, two-body, 1 s steps: at the apogee.
            const double half = 0.5 * abep::orbital_period_two_body(a);
            const abep::State far = abep::propagate(
                s, 0.0, half, 1.0, [](double, const abep::State& st) { return abep::gravity_acceleration(st.r, false); });
            CHECK_NEAR(abep::norm(far.r), ra, 1.0e-9 * ra);
            CHECK_NEAR(abep::norm(far.v), va, 1.0e-9 * va);
        }
        const abep::State same = abep::eccentric_orbit_state(400.0e3, 400.0e3, 0.9, 0.5, 1.7);
        const abep::State circle = abep::circular_orbit_state(400.0e3, 0.9, 0.5, 1.7);
        CHECK_NEAR(abep::norm(same.r - circle.r), 0.0, 1.0e-12 * abep::norm(circle.r));
        CHECK_NEAR(abep::norm(same.v - circle.v), 0.0, 1.0e-12 * abep::norm(circle.v));
        CHECK_THROWS(abep::eccentric_orbit_state(400.0e3, 399.0e3, 0.0), std::invalid_argument);
        CHECK_THROWS(abep::eccentric_orbit_state(400.0e3, std::numeric_limits<double>::quiet_NaN(), 0.0), std::invalid_argument);
    }
    {
        TEST("case 37: one revolution of drag decay on an eccentric orbit agrees with King-Hele's integral, with no propagator");
        // An exact exponential atmosphere to 14,000 km; perigee 200 km, equatorial, two-body, air that does not turn, 1 s steps.
        // Tolerance, written before the code: 1% of the change in the first revolution.
        const abep::DensityTable table = exponential(2.5e-11, 200.0e3, 45.0e3, 100.0e3, 14000.0e3);
        const abep::Satellite sat = satellite();
        for (const double e : {0.01, 0.05, 0.2, 0.5}) {
            const double rp = kEarthEquatorialRadius + 200.0e3;
            const double ra = rp * (1.0 + e) / (1.0 - e);
            const abep::State start =
                abep::eccentric_orbit_state(200.0e3, ra - kEarthEquatorialRadius, 0.0, 0.0, 0.0);
            const double a0 = abep::semi_major_axis(start);
            const double period = abep::orbital_period_two_body(a0);
            const abep::MissionResult run =
                abep::run_mission(sat, drag_only(start, period, 1.0), abep::ControllerConfig{}, table);
            CHECK(run.end_reason == abep::EndReason::Completed);
            const double propagated = abep::semi_major_axis(run.final_state) - a0;
            const double integral = per_revolution(table, drag_factor(sat), a0, e, 100000).da_m;
            std::printf("    e = %.2f: da in one revolution %.4f m propagated, %.4f m from the integral (%+.3f%%)\n", e, propagated,
                        integral, 100.0 * (propagated / integral - 1.0));
            CHECK(integral < 0.0);
            CHECK(std::fabs(propagated / integral - 1.0) <= 0.01);
        }
    }
    {
        TEST("case 38: a nearly circular eccentric orbit comes down in the time of the circular-orbit decay equation");
        // Case 19's atmosphere and satellite, an orbit of 200 x 200.1 km, to 120 km. Tolerance, written before the code: 1%.
        const abep::DensityTable table = exponential(2.5e-10, 200.0e3, 45.0e3, 10.0e3, 400.0e3);
        const abep::Satellite sat = satellite();
        const abep::State start = abep::eccentric_orbit_state(200.0e3, 200.1e3, 0.0, 0.0, 0.0);
        const abep::DecayResult d =
            abep::time_to_decay(sat, drag_only(start, 1.0, 10.0), table, 120.0e3, 60.0 * kDay);
        CHECK(d.decayed);
        // The circular equation, da/dt = -(Cd A / m) rho sqrt(GM a), from this orbit's semi-major axis, by Simpson's rule.
        const auto inverse_rate = [&](double a) {
            return 1.0 / (drag_factor(sat) * table.density(a - kEarthEquatorialRadius) * std::sqrt(kEarthGM * a));
        };
        const double a_stop = kEarthEquatorialRadius + 120.0e3;
        const double a_start = abep::semi_major_axis(start);
        const int n = 20000;
        const double h = (a_start - a_stop) / static_cast<double>(n);
        double sum = inverse_rate(a_stop) + inverse_rate(a_start);
        for (int i = 1; i < n; ++i) sum += inverse_rate(a_stop + h * static_cast<double>(i)) * (i % 2 == 1 ? 4.0 : 2.0);
        const double reference = sum * h / 3.0;
        std::printf("    200 x 200.1 km to 120 km: %.4f days propagated, %.4f from the circular equation (%+.3f%%)\n",
                    d.time_s / kDay, reference / kDay, 100.0 * (d.time_s / reference - 1.0));
        CHECK(std::fabs(d.time_s / reference - 1.0) <= 0.01);
    }
    {
        TEST("case 39: the exponential tail above a table's top");
        const abep::DensityTable& plain = abep::atmosphere_table(AtmosphereChoice::EcssModerate);
        const abep::DensityTable tail = plain.with_exponential_tail();
        CHECK_EQ(plain.tail_scale_height_m(), 0.0);
        // The scale height from the table's own rows at 880 and 900 km.
        const double top = plain.density(900.0e3);
        const double below = plain.density(880.0e3);
        const double scale_height = 20.0e3 / std::log(below / top);
        CHECK_NEAR(tail.tail_scale_height_m(), scale_height, 1.0e-12 * scale_height);
        CHECK_NEAR(tail.density(900.0e3), top, 1.0e-12 * top);
        for (const double above : {1.0e-6, 1.0, 1000.0, 39.0e3, 1100.0e3, 4000.0e3}) {
            const double want = top * std::exp(-above / scale_height);
            CHECK_NEAR(tail.density(900.0e3 + above), want, 1.0e-12 * want);
        }
        CHECK_EQ(tail.max_altitude_m(), 900.0e3);
        // Below the top the same machine code gives the same bits.
        for (double h = 100.0e3; h <= 900.0e3; h += 737.0) CHECK_EQ(opaque_look_up(tail, h), opaque_look_up(plain, h));
        // Each atmosphere's table with a tail is that atmosphere's own table below the top.
        for (const AtmosphereChoice choice :
             {AtmosphereChoice::Standard1976, AtmosphereChoice::EcssLow, AtmosphereChoice::EcssModerate, AtmosphereChoice::EcssHigh,
              AtmosphereChoice::EcssHighShortTerm}) {
            const abep::DensityTable& own = abep::atmosphere_table(choice);
            const abep::DensityTable& tailed = abep::atmosphere_table_with_tail(choice);
            CHECK(tailed.tail_scale_height_m() > 0.0);
            CHECK_EQ(tailed.max_altitude_m(), own.max_altitude_m());
            for (const double h : {130.0e3, 250.0e3, 433.0e3, 790.0e3}) CHECK_EQ(opaque_look_up(tailed, h), opaque_look_up(own, h));
        }
        CHECK_THROWS(tail.density(std::numeric_limits<double>::quiet_NaN()), std::out_of_range);
        CHECK_THROWS(tail.density(99.9e3), std::out_of_range);
        CHECK_THROWS(plain.density(900.001e3), std::out_of_range);
        CHECK_THROWS((abep::DensityTable({{100.0e3, 1.0e-7}, {200.0e3, 2.0e-7}}).with_exponential_tail()), std::invalid_argument);
        CHECK_THROWS((abep::DensityTable({{100.0e3, 1.0e-7}, {200.0e3, 1.0e-7}}).with_exponential_tail()), std::invalid_argument);
        // An orbit that climbs above the top: stopped without the tail, flown on with it.
        const abep::State start = abep::eccentric_orbit_state(215.0e3, 939.0e3, 0.0, 0.0, 0.0);
        const double one_period = abep::orbital_period_two_body(abep::semi_major_axis(start));
        const abep::MissionResult stopped =
            abep::run_mission(satellite(), drag_only(start, one_period, 10.0), abep::ControllerConfig{}, plain);
        CHECK(stopped.end_reason == abep::EndReason::AltitudeOutOfRange);
        CHECK(stopped.left_through_top);
        CHECK(stopped.elapsed_s < 0.5 * one_period);
        const abep::MissionResult flown =
            abep::run_mission(satellite(), drag_only(start, one_period, 10.0), abep::ControllerConfig{}, tail);
        CHECK(flown.end_reason == abep::EndReason::Completed);
        CHECK(!flown.left_through_top);
    }
    {
        TEST("case 40 (part): without drag the semi-major axis drifts under 1 m in 1000 orbits at 10 s");
        // The propagator's own error over a long lifetime, which it would add to drag as a false decay. Estimated before the code
        // from RK4's amplitude factor at 10 s: about 0.1 m.
        const auto two_body = [](double, const abep::State& st) { return abep::gravity_acceleration(st.r, false); };
        for (const abep::State& start : {abep::circular_orbit_state(600.0e3, 0.9, 0.0, 0.0),
                                         abep::eccentric_orbit_state(300.0e3, 1500.0e3, 0.9, 0.0, 0.0)}) {
            const double a0 = abep::semi_major_axis(start);
            const double span = 1000.0 * abep::orbital_period_two_body(a0);
            const double drift = abep::semi_major_axis(abep::propagate(start, 0.0, span, 10.0, two_body)) - a0;
            std::printf("    a = %.0f km: %+.4f m in 1000 orbits at 10 s\n", a0 / 1000.0, drift);
            CHECK(std::fabs(drift) <= 1.0);
        }
    }
    {
        TEST("case 41: Sputnik 1 lasts longer in the model than its 92 days, even in the high short-term profile (finding 32)");
        // 83.6 kg, a sphere 58 cm across, Cd 2.2, 215 x 939 km, 65.10 deg, argument of perigee 0 (none was found), to 120 km.
        // Written before the code: 92 days between the lifetimes in the moderate and the high short-term profile, and within a
        // factor of 2 of the high long-term one. The first half is NOT MET, as the independent estimate predicted before the
        // code; the second half is met.
        abep::RunSettings s;
        s.altitude_km = 215.0;
        s.apogee_altitude_km = 939.0;
        s.inclination_deg = 65.10;
        s.mass_kg = 83.6;
        s.frontal_area_m2 = kPi * 0.29 * 0.29;
        s.drag_coefficient = 2.2;
        const abep::DecayResult moderate = historical_lifetime(s, AtmosphereChoice::EcssModerate, 1000.0);
        const abep::DecayResult high = historical_lifetime(s, AtmosphereChoice::EcssHigh, 1000.0);
        const abep::DecayResult short_term = historical_lifetime(s, AtmosphereChoice::EcssHighShortTerm, 1000.0);
        std::printf("    Sputnik 1, days to 120 km: moderate %.1f, high %.1f, high short term %.1f (published 92)\n",
                    moderate.time_s / kDay, high.time_s / kDay, short_term.time_s / kDay);
        CHECK(moderate.decayed && high.decayed && short_term.decayed);
        // The tolerance is not changed. These two checks keep the gap from changing unnoticed (the high short-term lifetime
        // 1.2 to 2 times the 92 days); they do not say it is right.
        CHECK(short_term.time_s / kDay / 92.0 > 1.2 && short_term.time_s / kDay / 92.0 < 2.0);
        CHECK(short_term.time_s < high.time_s && high.time_s < moderate.time_s);
        CHECK(high.time_s / kDay / 92.0 <= 2.0 && 92.0 / (high.time_s / kDay) <= 2.0);  // the second half: a factor of 2, met
    }
    {
        TEST("case 43: lifetimes change the way physics says");
        // Cd A / m = 0.22 m^2/kg (10 kg, 1 m^2) keeps the runs short.
        const auto lifetime = [](double perigee_km, double mass_kg, AtmosphereChoice choice) {
            const abep::State start = abep::eccentric_orbit_state(units::km_to_m(perigee_km), 1000.0e3, units::deg_to_rad(51.6),
                                                                  units::deg_to_rad(30.0), 0.0);
            abep::Scenario sc = drag_only(start, 1.0, 10.0);
            sc.include_j2 = true;
            sc.corotating_atmosphere = true;
            const abep::DecayResult d = abep::time_to_decay(satellite(mass_kg), sc, abep::atmosphere_table_with_tail(choice),
                                                            120.0e3, 3.0 * abep::kSecondsPerYear);
            CHECK(d.decayed);
            return d.time_s;
        };
        const double p200 = lifetime(200.0, 10.0, AtmosphereChoice::EcssModerate);
        const double p250 = lifetime(250.0, 10.0, AtmosphereChoice::EcssModerate);
        const double p300 = lifetime(300.0, 10.0, AtmosphereChoice::EcssModerate);
        CHECK(p200 < p250 && p250 < p300);
        const double twice_the_area = lifetime(250.0, 5.0, AtmosphereChoice::EcssModerate);
        const double four_times = lifetime(250.0, 2.5, AtmosphereChoice::EcssModerate);
        CHECK(four_times < twice_the_area && twice_the_area < p250);
        const double low = lifetime(250.0, 10.0, AtmosphereChoice::EcssLow);
        const double high = lifetime(250.0, 10.0, AtmosphereChoice::EcssHigh);
        const double short_term = lifetime(250.0, 10.0, AtmosphereChoice::EcssHighShortTerm);
        CHECK(short_term < high && high < p250 && p250 < low);
        std::printf("    250 x 1000 km, 0.22 m^2/kg: low %.1f d, moderate %.1f, high %.1f, high short term %.1f\n", low / kDay,
                    p250 / kDay, high / kDay, short_term / kDay);
    }
    {
        TEST("case 44: a whole eccentric lifetime, propagated, agrees with the averaged equations integrated in time");
        // Equatorial 250 x 1500 km, the moderate profile with its tail (the apogee is above the 900 km table), 0.22 m^2/kg,
        // two-body gravity, air that does not turn, to 120 km. Tolerance, written before the code: 2%.
        const abep::DensityTable& table = abep::atmosphere_table_with_tail(AtmosphereChoice::EcssModerate);
        const abep::Satellite sat = satellite(10.0);
        const abep::State start = abep::eccentric_orbit_state(250.0e3, 1500.0e3, 0.0, 0.0, 0.0);
        const abep::DecayResult d =
            abep::time_to_decay(sat, drag_only(start, 1.0, 10.0), table, 120.0e3, 3.0 * abep::kSecondsPerYear);
        CHECK(d.decayed);
        const double rp = kEarthEquatorialRadius + 250.0e3;
        const double ra = kEarthEquatorialRadius + 1500.0e3;
        const double averaged =
            averaged_lifetime_s(table, drag_factor(sat), 0.5 * (rp + ra), (ra - rp) / (ra + rp), 120.0e3);
        std::printf("    250 x 1500 km to 120 km: %.2f days propagated, %.2f averaged (%+.2f%%)\n", d.time_s / kDay,
                    averaged / kDay, 100.0 * (d.time_s / averaged - 1.0));
        CHECK(std::fabs(d.time_s / averaged - 1.0) <= 0.02);
    }
    {
        TEST("case 45: a satellite above the density table, or leaving it through the top, has not decayed (finding 31)");
        struct Case {
            double altitude_km;
            AtmosphereChoice choice;
        };
        for (const Case c : {Case{950.0, AtmosphereChoice::EcssLow}, Case{1200.0, AtmosphereChoice::Standard1976},
                             Case{895.0, AtmosphereChoice::EcssModerate}, Case{995.0, AtmosphereChoice::Standard1976}}) {
            abep::RunSettings s;
            s.altitude_km = c.altitude_km;
            const abep::Mission m = abep::make_mission(s);
            const abep::DensityTable& table = abep::atmosphere_table(c.choice);
            const abep::DecayResult d = abep::time_to_decay(m.satellite, m.scenario, table, 0.0, 30.0 * kDay);
            CHECK(!d.decayed);
            CHECK(d.above_table);
            const double period = abep::orbital_period_two_body(abep::semi_major_axis(m.scenario.initial));
            CHECK(d.time_s >= 0.0 && d.time_s < period);
            // Already above it at the start: no time at all.
            if (c.altitude_km > units::m_to_km(table.max_altitude_m())) CHECK_EQ(d.time_s, 0.0);
            s.atmosphere = static_cast<double>(static_cast<int>(c.choice));
            s.duration_days = 0.01;
            const std::vector<abep::KeyValue> rows = abep::summary_rows(abep::simulate(s));
            CHECK(row(rows, "decayed") == "0");
            CHECK(row(rows, "decay_above_table") == "1");
        }
        // Below the table, at the stop altitude, or through the bottom within a step: decayed, as before.
        const abep::DensityTable& ussa = abep::atmosphere_table(AtmosphereChoice::Standard1976);
        for (const double altitude_km : {90.0, 101.0, 150.0}) {
            abep::RunSettings s;
            s.altitude_km = altitude_km;
            const abep::Mission m = abep::make_mission(s);
            const abep::DecayResult d = abep::time_to_decay(m.satellite, m.scenario, ussa, 0.0, 30.0 * kDay);
            CHECK(d.decayed);
            CHECK(!d.above_table);
        }
        // A mission run with no stop altitude that starts below the table fails its first lookup, and not through the top.
        abep::RunSettings buried;
        buried.altitude_km = 90.0;
        buried.duration_days = 0.01;
        const abep::Mission under = abep::make_mission(buried);
        const abep::MissionResult none = abep::run_mission(under.satellite, under.scenario, under.controller, ussa);
        CHECK(none.end_reason == abep::EndReason::AltitudeOutOfRange);
        CHECK(!none.left_through_top);
        abep::RunSettings stop;
        stop.altitude_km = 200.0;
        const abep::Mission m = abep::make_mission(stop);
        const abep::DecayResult at_stop = abep::time_to_decay(m.satellite, m.scenario, ussa, 150.0e3, 30.0 * kDay);
        CHECK(at_stop.decayed && !at_stop.above_table);
        // A sweep says it too: the columns are there, and the orbit above the table is marked.
        abep::RunSettings quick;
        quick.duration_days = 0.01;
        quick.decay_max_years = 0.01;
        quick.atmosphere = 1.0;
        std::ostringstream out;
        abep::write_sweep_csv(out, quick, {{"altitude_km", {700.0, 950.0}}});
        const std::string csv = out.str();
        const std::string header = csv.substr(0, csv.find('\n'));
        CHECK(header.find("decayed,decay_time_days,decay_time_years,decay_above_table,hold_status") != std::string::npos);
        std::vector<std::string> lines;
        std::istringstream in(csv);
        for (std::string line; std::getline(in, line);) lines.push_back(line);
        CHECK_EQ(lines.size(), static_cast<std::size_t>(3));
        if (lines.size() == 3) {
            const auto field = [&](const std::string& line, const std::string& column) {
                std::istringstream names(header);
                std::istringstream values(line);
                std::string name;
                std::string value;
                while (std::getline(names, name, ',')) {
                    std::getline(values, value, ',');
                    if (name == column) return value;
                }
                return std::string("(no column)");
            };
            CHECK(field(lines[1], "decay_above_table") == "0");
            CHECK(field(lines[2], "decay_above_table") == "1");
            CHECK(field(lines[2], "decayed") == "0");
        }
    }
    {
        TEST("an eccentric run through the settings: the tail, no hold power, the years, and what is refused");
        abep::RunSettings s;
        s.altitude_km = 215.0;
        s.apogee_altitude_km = 939.0;
        s.atmosphere = 2.0;
        s.duration_days = 0.2;
        s.decay_max_years = 0.05;
        const abep::FullRun r = abep::simulate(s);
        CHECK(r.run.end_reason == abep::EndReason::Completed);  // it climbed above 900 km and flew on, on the tail
        double highest = 0.0;
        for (const abep::Sample& sample : r.run.samples) highest = std::max(highest, sample.altitude_m);
        CHECK(highest > 900.0e3);
        CHECK(!r.have_hold);
        CHECK(r.hold_note.find("eccentric") != std::string::npos);
        const std::vector<abep::KeyValue> rows = abep::summary_rows(r);
        CHECK(row(rows, "hold_status") == "(no row)");
        CHECK(row(rows, "decay_above_table") == "0");
        CHECK_NEAR(std::stod(row(rows, "decay_time_years")), std::stod(row(rows, "decay_time_days")) / 365.25,
                   1.0e-15 * std::stod(row(rows, "decay_time_years")));
        // An apogee equal to the perigee is a circle, whose hold power is computed.
        s.apogee_altitude_km = 215.0;
        const abep::FullRun circle = abep::simulate(s);
        CHECK(circle.have_hold);
        // A circle above the table still stops where the table does.
        abep::RunSettings high;
        high.altitude_km = 950.0;
        high.atmosphere = 2.0;
        high.duration_days = 0.01;
        CHECK(abep::simulate(high).run.end_reason == abep::EndReason::AltitudeOutOfRange);
        // The argument of perigee reaches the orbit: at 90 degrees the perigee is the northernmost point.
        abep::RunSettings turned = s;
        turned.apogee_altitude_km = 939.0;
        turned.arg_perigee_deg = 90.0;
        const abep::Mission m = abep::make_mission(turned);
        CHECK(m.scenario.initial.r.z > 0.7 * abep::norm(m.scenario.initial.r));
        CHECK_NEAR(std::remainder(elements(m.scenario.initial).arg_perigee - 0.5 * kPi, 2.0 * kPi), 0.0, 1.0e-9);
        // An apogee below the perigee is refused, with the setting named; so is a negative one.
        for (const double bad : {200.0, -1.0}) {
            abep::RunSettings b = s;
            b.apogee_altitude_km = bad;
            try {
                (void)abep::make_mission(b);
                CHECK(false);
            } catch (const std::invalid_argument& e) {
                CHECK(std::string(e.what()).find("apogee_altitude_km") != std::string::npos);
            }
        }
    }
}
