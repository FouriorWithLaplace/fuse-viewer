# VSC fusion glossary and ambiguity rules

This bundled knowledge base describes VSC, formerly named PolyFusion. Current code and `ConfigSpec` metadata take precedence over historical documents.

## Q, Qfus, q, and q95

- `Qfus = Pfus / Pheat` is fusion gain. VSC caps the displayed `Qfus`; inspect `Qfus_raw`, `Pheat`, and `ignited` when the value is extremely large.
- `q` is the cylindrical tokamak safety-factor diagnostic.
- `q95` is the shaped edge safety factor near 95% poloidal flux and is the preferred engineering red-line diagnostic in VSC.
- Chinese users may type `q大于3` while meaning either fusion gain or safety factor. This is a critical ambiguity: ask whether the objective is `Qfus > 3` or `q95 > 3` before changing parameters.

## Common design words

- **Compact / 紧凑型**: prefer smaller major radius, characteristic length, or plasma volume. It is not a numeric limit. Report the chosen size metric and retain feasibility checks.
- **Magnetic-field limit / 磁场上限**: a hard engineering constraint, not automatically the operating value. Map it to `BT0` for tokamak, `B0` for stellarator, `B_e` for FRC, `B_ring` for dipole, and `B_vac` for the mirror central cell. Mirror throat field is approximately `B_vac * R_mirror`.
- **POPCON**: a two-dimensional operating-space scan, usually over temperature and density, with power or constraint contours. A single point is not a POPCON map.
- **Ignition / 点火**: alpha heating closes the modeled power balance with non-positive required external heating. Interpret `ignited`, `Qfus_raw`, and `Pheat` together.
- **Confinement / 约束**: VSC may prescribe `tauE` or use a scaling/closure. A high gain obtained from an aggressive prescribed confinement time is conditional, not a prediction that the device will achieve it.
- **Beta / beta**: plasma pressure relative to magnetic pressure. Use the configuration-specific diagnostic (`betaN`, `betaT`, `beta`, `beta_in`, or `beta_o_limit`) rather than treating all beta values as interchangeable.

## Requirement parsing

Separate hard constraints such as `B <= 3 T`, objectives such as `Qfus >= 3`, preferences such as compactness, and unspecified choices such as configuration or reaction. Clarify only missing information that changes the physical objective. Label all defaults and preset assumptions.
