# VSC configuration parameter and diagnostic map

## Tokamak

Geometry and field inputs include `R0` major radius, `A=R0/a` aspect ratio, `kappa` elongation, `delta` triangularity, `BT0` on-axis toroidal field, and `Ip` plasma current. Plasma inputs include `ni0`, `Ti0`, composition, profile exponents, and confinement controls. For design decisions inspect `valid`, `Pfus`, `Qfus`, `Pheat`, `Pwall`, radiation, `q95`, `betaN`, `nbar_o_nGw`, `H98`, and geometry. Increasing current can improve density access but generally reduces safety factor; reducing size at fixed field and gain can increase wall loading and confinement demand.

## Magnetic mirror

The central cell uses radius `a_c`, effective center-cell length `L_c`, central vacuum field `B_vac`, and mirror ratio `R_mirror`; the throat field is approximately `B_vac * R_mirror`. `f_throat` describes throat-length allocation in the geometry model, not a separate magnetic-field limit. Inspect `valid`, gain and power terms, `beta`, end/collisional fluxes, `tau_E`, `ntau`, `Past_domain`, `R_mc`, and throat area. A central-field limit does not imply the same limit at the throat.

## Field-reversed configuration (FRC)

Main geometry/field inputs include separatrix radius `r_s`, separatrix length `l_s`, wall radius `r_w`, and external field `B_e`; temperature inputs are `Ti` and `Te`. Inspect `valid`, gain and power terms, `beta`, `x_s`, `s_param`, `s_over_E`, trapped flux, resistive time, and confinement diagnostics. FRC is geometrically compact, but compactness does not remove kinetic, tilt-stability, transport, or wall-loading constraints.

## Dipole

Inputs include ring radius `r_ring`, plasma size `R_p`, ring field `B_ring`, density `n0`, temperatures, and confinement. Inspect `valid`, gain and power terms, `beta_in`, `beta_out`, `U_ratio`, `L_in`, volume, and wall area. For the finite-ring model, the implemented table requires `R_p / r_ring <= 16`. VSC dipole results are strongly conditional on prescribed confinement.

## Stellarator

Inputs include major radius `R0`, minor radius `a`, field periods `N_fp`, field `B0`, near-axis shaping `etabar`, optional boundary/equilibrium geometry, density, temperature, and confinement controls. Inspect `valid`, gain and power terms, `betaT`, `beta_o_limit`, `nbar_o_Sudo`, `H_ISS04`, `iota`, and geometry. A reduced 0-D or near-axis model does not replace 3-D equilibrium, neoclassical transport, coil, or island analysis.
