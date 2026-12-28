<div align="center">

# Flim

**A Vulkan renderer with a live finite volume workbench.**
Write a few lines of math, watch the fields evolve on the mesh, in real time.

![C++20](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus)
![Vulkan](https://img.shields.io/badge/Vulkan-renderer-red?logo=vulkan)
![Kokkos](https://img.shields.io/badge/Kokkos-OpenMP%20%7C%20CUDA%20%7C%20HIP-6c4b9c)
![ImGui](https://img.shields.io/badge/Dear%20ImGui-docking-555)

<img src="res/images/app.png" alt="The fields workbench: a heat equation solved on a 24³ box, clipped through the middle" width="100%">

</div>

---

## Highlights

- **A small algebraic language** for finite volumes: fields, functions of
  mesh elements, sums over neighbours, matrices, solves, `if` and `for`.
  No built-in operators: gradients, divergences and boundary conditions are
  a few readable lines you own.
- **Fields live on the device.** Every statement on a field is a Kokkos
  kernel (OpenMP, CUDA, HIP); the script itself only drives the control flow.
- **Implicit solvers included.** `assemble` builds the sparse Jacobian of any
  residual (pattern from the mesh connectivity, values by colored finite
  differences), `solve` runs a Jacobi preconditioned BiCGSTAB, `solve r for u`
  runs Newton.
- **Live visualization.** `export u as temperature at t` sends frames to a
  ParaView-like viewer: colormaps, arrows, clip planes, thresholds,
  timeline and playback, 2D and 3D.
- **Real meshes.** Cartesian boxes and 2D grids, Gmsh, VTK / VTU, and any
  closed surface (obj, stl, gltf...) voxelized into hexahedra.
- **Keyboard first.** Vim-like keys, a fuzzy command palette, dockable panels,
  dark and light themes.

## Gallery

<table>
  <tr>
    <td width="50%"><img src="res/images/heat-2d.gif" alt="Heat diffusing on a 64x64 grid"></td>
    <td width="50%"><img src="res/images/poisson-field.png" alt="Electric field of two charges, arrows over the magnitude"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Heat equation</b> on a 64×64 grid, implicit Euler, 100 steps (<code>res/heat.flim</code>)</sub></td>
    <td align="center"><sub><b>Electric field</b> of two charges: −∇u on the cells, drawn as arrows (<code>res/poisson.flim</code>)</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="res/images/heat-3d-clip.png" alt="Initial temperature inside a 3D box, seen through a clip plane"></td>
    <td width="50%"><img src="res/images/poisson-potential.png" alt="Potential of two opposite charges with zero boundary"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Clip plane</b> through a 24³ box: the hot spot inside</sub></td>
    <td align="center"><sub><b>Poisson potential</b>, u = 0 on the boundary, one explicit sparse solve</sub></td>
  </tr>
</table>

## A taste of the language

The whole heat equation, from the gradient on faces to the time loop:

```rust
let dt = 0.01
field u(cell c) = exp(-20 * (x(c)^2 + y(c)^2))   // one value per cell
field u_old = u

// two point gradient on faces, no flux through the boundary
fn du(face f) = sum(cell k in f : -u(k) * normal(f, k))
fn dx(face f) = sum(cell k in f : -dot(bary(k), normal(f, k)))
fn grad_u(face f) = if(boundary(f), vec(0, 0, 0), du(f) / dx(f))

// what flows out through the faces, per volume
fn flux(face f) = 0.05 * grad_u(f)
fn div_flux(cell c) = sum(face f in c : area(f) * dot(flux(f), normal(f, c))) / vol(c)
fn heat(cell c) = (u(c) - u_old(c)) / dt - div_flux(c)

export u as temperature at 0
for n in 1..101 {
  u_old = u
  solve heat for u                       // Newton + assembled Jacobian
  export u as temperature at n * dt      // one frame per time step
}
```

The same with an explicit matrix, for a linear problem:

```rust
matrix A = assemble(r, u)     // d r(i) / d u(j), sparse, on the device
field r0 = r
field rhs(cell c) = -r0(c)
u = solve(A, rhs)             // BiCGSTAB, Jacobi preconditioner
```

## Quick start

```sh
$ ./setup-dev.sh                          # conda / mamba environment + build/
$ cmake --build build -j
$ cd build
$ ./simulations/fields/fields 64x64 ../res/heat.flim
```

Press <kbd>Enter</kbd> to run the script, <kbd>t</kbd> to play the frames,
<kbd>n</kbd> / <kbd>p</kbd> to switch the displayed export, <kbd>?</kbd> for
every shortcut and <kbd>Ctrl</kbd>+<kbd>Space</kbd> for every command.

```sh
$ ./simulations/fields/fields               # no mesh, empty script
$ ./simulations/fields/fields 20            # 20x20x20 cells in [-1, 1]^3
$ ./simulations/fields/fields 64x64         # 2D grid in [-1, 1]^2
$ ./simulations/fields/fields 40x20x10      # box
$ ./simulations/fields/fields part.msh      # or any loadable mesh file
```

The app opens without a mesh and with the script paused: generate a mesh
with <kbd>g</kbd> <kbd>b</kbd> (or Properties > Mesh source), open one with
<kbd>Ctrl</kbd>+<kbd>O</kbd>, open a script with <kbd>g</kbd> <kbd>o</kbd>.
Nothing runs until Run (<kbd>Enter</kbd>); after that, every edit runs the
script again.

---

## The language

A script runs top to bottom, once. Control flow and scalar variables are on
the host; fields are Kokkos views in the default memory space and every
statement on a whole field is a parallel kernel. There is no loop over
elements in a script: the parallelism is in the operators. <kbd>g</kbd>
<kbd>?</kbd> shows the full syntax in the app.

| statement | meaning |
|---|---|
| `let n = 10` | scalar variable (`n = n + 1` later) |
| `fn f(cell c) = ...` | function of element indices (`cell`, `face`, `edge`, `node`), any number of them |
| `fn total() = ...` | function without index: a single value |
| `field u(cell c) = ...` | field: one value (scalar or vector) per element |
| `u(cell c) = ...` | set it again, from the current values of every field |
| `field v = u` | copy of a field, or of a function with one index |
| `matrix A = assemble(r, u)` | sparse Jacobian d r(i) / d u(j) |
| `field x = solve(A, b)` | A x = b |
| `field y = A * x` | matrix times field |
| `solve r for u` | change u so that r(i) = 0 everywhere (Newton) |
| `if c { } else if d { } else { }` | branches |
| `for n in 0..N { }` | n = 0 .. N − 1 |
| `export u as name at t` | frame of `name` at time `t` (same name and time: replaced) |
| `print "text", n, u` | to the console (a field prints its range and mean) |

**Expressions.** Sums are the only reduction:
`sum(cell k in c : ...)` iterates over the cells around `c` (neighbours of a
cell, cells of a face or a node), `sum(face f in c : ...)`,
`sum(edge e in c : ...)`, `sum(node n in c : ...)` likewise, and
`sum(cell k : ...)` over the whole mesh gives a single value.
Geometry: `x y z bary vol area normal(f) normal(f, c) boundary length
tangent id`. Vectors: `vec dot cross norm v.x`. Math: `+ - * / % ^`, the
usual functions and `pi`. Conditions give 1 or 0 (`< <= > >= == !=`,
`and or not`, `&& || !`, `if(c, a, b)`), per component on vectors, with
`all` / `any` to reduce.

**Matrices.** The structure of `assemble(r, u)` comes from the sums of `r`
(which elements of `u` each `r(i)` reads), computed once on the host with a
greedy distance-2 coloring of the columns. The values are central finite
differences of `r`, all the columns of a color at once, on the device:
exact for a residual linear in `u`. A residual reading `u` in a whole-mesh
sum is rejected (every row would depend on every element).

**Exports and time.** Each export name keeps one frame per time, sorted.
The timeline and playback go through the frames of the displayed export and
follow new ones while the script runs; the color range can cover every frame
so a color keeps its meaning through time. Fields that are not exported are
listed, folded, under *debug* in the Pipeline Browser.

## The app

The window follows ParaView's layout: toolbar on top, Pipeline Browser,
View, Properties and Information on the left, the render view with a color
legend and orientation axes, the script editor and the Time panel (run
status, last solve, frames, console). Every panel docks anywhere; the layout
and the theme are saved in `fields_layout.ini`.

The app is in NORMAL mode: keys run actions and sequences such as
<kbd>g</kbd> <kbd>c</kbd> work as in vim. Typing in a text field is INSERT
mode (<kbd>i</kbd> jumps into the editor), <kbd>Esc</kbd> goes back.

| keys | action |
|---|---|
| `w a s d`, `space`/`shift`, `h j k l` | move / look (2D: pan, zoom, pan) |
| `x y z` (`X Y Z`) | view from +axis (−axis) |
| `v` / `r` / `g i` | 2D (parallel projection) / reset camera / isometric |
| `Enter` / `Esc` / `g s` | run the script / pause it / resume it |
| `n` / `p` | next / previous export |
| `t` / `,` `.` / `0` `$` | play / previous, next frame / first, last frame |
| `e` `m` `u` | cell edges, colormap, rescale range |
| `g U` | color range over all frames / current frame only |
| `c` `[` `]` `g c` `g f` | clip plane, move it, axis, flip |
| `Ctrl+O`, `g b` | open a mesh file, generate a box or a 2D grid |
| `g o`, `g w`, `g W` | open a script (from `res/`), save it, save it as |
| `\` , `g1`..`g6` | hide all panels, toggle one panel |
| `g d` | dark / light theme |

Caps Lock acts as Escape when the session's XKB options remap it
(`caps:escape`, `caps:swapescape`, from `XKB_DEFAULT_OPTIONS` or Hyprland's
`input:kb_options`): GLFW reports keys by physical position, so the remap
alone would not reach the app. `FIELDS_SCRIPT="n n <CR> c"` feeds keys at
startup, for automated checks.

### Meshes

- **box**: Cartesian grid with any amount of cells and bounds, in 3D or 2D
  (z = 0 plane, shown from +Z; `g b` with 2 numbers: `nx ny`),
- **Gmsh** `.msh` (ASCII 2.2 or 4.1): tetrahedra, hexahedra, prisms,
  pyramids (high order elements reduced to their corners),
- **VTK** legacy `.vtk` (ASCII or binary; unstructured, structured and
  rectilinear grids) and XML `.vtu` (ascii, base64 or appended data, zlib),
- **any surface** read by assimp (obj, stl, ply, fbx, gltf...): the inside
  of the closed surface is voxelized into hexahedra.

In 2D, edges are the faces (same ids) and face values are drawn as segments;
in 1D, edges are the cells.

## Architecture

```
 script (.flim) ──► parser ──► AST ─┬─► statements ──► runtime (host: control flow, variables)
                                    │                     │
                                    └─► expressions ──► bytecode ──► Kokkos kernels (device)
                                                                         │
                    sparse: pattern + coloring (host)    fields, matrices, BiCGSTAB (device)
                                                                         │
                                               exports (frames by name and time)
                                                                         │
                             field_view kernels ──► Vulkan vertex buffers (GPU memory)
```

- `src/fvm/mesh`: the FVMcpp mesh extended to 3D (polygon faces,
  polyhedral cells, edges); `mesh_io` (cell lists, Gmsh, voxelization),
  `vtk_io`.
- `src/fvm/expr`: `parser`, `compiler` (expressions to a stack bytecode,
  calls inlined, whole-mesh sums hoisted into a `parallel_reduce`),
  `program` (the interpreter run per element), `evaluator`, `sparse`
  (pattern, assembly, SpMV, BiCGSTAB), `script` (the runtime).
- `src/api/fvm`: `field_view` (rendering of a result: colors, arrows,
  tubes, clip, threshold) and `mesh_loader`.
- `simulations/fields`: the application (`app`, `actions`, `panels`,
  `theme`); `res/`: demo scripts and these images.

Fields stay in GPU memory from their computation to the screen: the kernels of
`field_view` write straight into the device local Vulkan vertex buffers, shared
with CUDA or HIP through external memory (`src/vulkan/buffers`). The host only
gets scalars (reductions, printed values), and builds what depends on the mesh
alone: its connectivity, and the pattern and coloring of the matrices.

---

## Building

### Prerequisites
- [Mamba](https://mamba.readthedocs.io/en/latest/installation/mamba-installation.html)
  or [Conda](https://docs.conda.io/projects/conda/en/latest/user-guide/install/index.html)
- [Kokkos](https://github.com/kokkos/kokkos) compiled for your target
  architecture with a GPU backend (CUDA or HIP). `-DFLIM_ALLOW_CPU=ON` accepts
  a CPU only Kokkos (OpenMP)

### Environment
`setup-dev.sh` installs the dependencies with Mamba or Conda and sets up the
`build/` folder:

```sh
$ ./setup-dev.sh
```

or by hand:

```sh
$ mamba env create -f env.yml   # or conda
$ mamba activate flim-env
$ mkdir -p build && cd build && cmake .. && make -j$(nproc)
```

Without conda, the renderer needs the system packages for the Vulkan
headers, assimp, glfw and Eigen (Arch: `vulkan-headers assimp glfw eigen
shaderc`). Simulations writing Vulkan buffers from Kokkos (`cloth`,
`default`, `lod`) are skipped when Kokkos has no HIP or CUDA backend.

### Core only, and tests
`flim_fvm` (meshes and the language) and its tests only need Kokkos:

```sh
$ cmake -S . -B build -DFLIM_BUILD_RENDERER=OFF
$ cmake --build build && ./build/fvm_tests
```

## Contributing
Feel free to open issues or submit pull requests to improve Flim!

## Notes
If facing an issue with libpthread on Arch Linux while compiling, see
https://bbs.archlinux.org/viewtopic.php?id=244500.
