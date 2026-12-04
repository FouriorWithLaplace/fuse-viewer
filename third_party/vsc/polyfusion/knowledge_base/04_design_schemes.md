# Starting schemes and VSC design workflow

These schemes are search starting points. They are not validated reactor designs, guaranteed feasible regions, or substitutes for external engineering analysis. Always load current metadata and a nearby preset before selecting exact values.

## General bounded design workflow

1. Translate the request into configuration, reaction, hard limits, objectives, preferences, and missing choices.
2. Select the nearest documented preset as a labelled baseline; do not invent unsupported parameter names.
3. Run the baseline. Reject invalid output and identify binding diagnostics.
4. Change a small, physically motivated set of parameters. For a design request, compare at least a baseline and one candidate when tool budget allows.
5. Rank only tested candidates. Report their exact inputs, outputs, red-line status, confinement assumptions, and unresolved engineering risks.
6. For a robust design, follow a single-point study with a POPCON scan and sensitivity analysis. The current chat `run_case` tool is a bounded point explorer, not a formal optimizer.

## Compact tokamak starting scheme

Use a compact tokamak preset such as SPARC or another current compact-device preset as the initial topology, then impose the user's `BT0` cap. Treat compactness through `R0` or plasma volume while retaining aspect ratio and shaping. Explore density and temperature for fusion gain, then check `q95`, `betaN`, Greenwald fraction, `H98`, wall loading, radiation, and confinement. With a low field cap such as 3 T, do not assume a high-field compact preset remains feasible after merely lowering `BT0`; current, size, density, temperature, and confinement must be rebalanced.

## Mirror starting scheme

Choose the nearest central-cell preset, impose `B_vac` and separately check `B_vac * R_mirror` against any throat-field limit. Adjust center-cell radius/length, mirror ratio, density, temperature, and confinement assumptions. Compare gain against beta and end-loss diagnostics. Compactness may refer to `L_c`, `a_c`, or total throat-inclusive length; state which one is minimized.

## FRC starting scheme

Use a current FRC preset and treat `r_s`, `l_s`, and `B_e` as the main compact geometry/field controls. Explore temperature and field or density as supported by metadata. Require acceptable `s_param`, optionally screen `s_over_E`, and disclose confinement and resistive-time assumptions. A visually compact separatrix is not by itself a viable operating point.

## Dipole starting scheme

Use a documented dipole preset, preserve finite-ring domain limits, and vary plasma/ring scale, `B_ring`, density, temperature, and prescribed confinement cautiously. Check beta and wall/loading implications. Because the loss closure is limited, present dipole candidates primarily as conditional sensitivity cases.

## Stellarator starting scheme

Use the nearest current stellarator preset and preserve its geometry family. Apply `B0` and size limits, then explore density, temperature, and confinement scaling. Check Sudo density, beta, `H_ISS04`, iota, geometry provenance, and radiation. Do not mix device geometries or claim coil feasibility from the 0-D result.
