# VSC feasibility checks and trust boundary

## Cross-configuration checks

Reject `valid=0` points. Check power balance, radiation, wall loading, confinement assumptions, density/pressure limits, and geometry together. `Qfus > 1` or `Qfus > 3` alone is not a feasible design. Extremely high capped gain may indicate modeled ignition and must be interpreted using `Qfus_raw`, `Pheat`, and `ignited`.

## Configuration-specific red lines

- Tokamak: commonly inspect `q95 >= 3`, `betaN <= 3.5`, `nbar_o_nGw <= 1`, and the assumed `H98` (often treated cautiously above about 1.5). These are screening criteria, not universal hard laws for every experiment.
- Mirror: inspect `beta`, end losses, collisionality/domain diagnostics, throat field, and confinement closure. The default best-window beta ceiling in current metadata is 0.6.
- FRC: inspect `s_param` and optionally `s_over_E`; current metadata uses `s_param >= 2` as a soft kinetic-validity hint and `s_over_E <= 4` as an optional tilt-stability screen.
- Dipole: inspect `beta_in <= 1`, geometry validity, finite-ring domain, and the prescribed confinement assumption.
- Stellarator: inspect `betaT`, `nbar_o_Sudo`, `H_ISS04`, iota, and geometry provenance. Current best-window metadata uses a 5% beta ceiling and a Sudo-density ceiling.

## What VSC can and cannot establish

VSC is suitable for 0-D education, concept screening, conditional power-balance studies, and trend comparisons. It cannot by itself establish coil feasibility, stress, blanket and shielding design, materials lifetime, divertor or end-loss heat handling, thermal hydraulics, control and stability, current drive, maintenance, licensing, net electric output, or construction cost. Report a VSC candidate as a conditional operating-point concept, not a validated reactor design.

## Confinement disclosure

When `use_tauE` prescribes energy confinement, the result answers: “if this confinement time is achieved, how does the 0-D power balance close?” It does not predict that the device will achieve that confinement. Always report the confinement mode and its value or scaling factor.
