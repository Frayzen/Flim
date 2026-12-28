# Flim

Flim is a simulation and rendering project with a structured CMake-based build system. It includes support for shaders, textures, and various simulations.

## Setup and Development

### Prerequisites
To compile Flim, you need:
- [Mamba](https://mamba.readthedocs.io/en/latest/installation/mamba-installation.html) or [Conda](https://docs.conda.io/projects/conda/en/latest/user-guide/install/index.html)
- [Kokkos V3.7.01](https://github.com/kokkos/kokkos/releases/tag/3.7.01) compiled for your target architecture 

### Environment Setup
To set up the development environment, use the `setup-dev.sh` script. This script will install required dependencies using Mamba or Conda and setup the cmake `build/` folder.

```sh
$ ./setup-dev.sh
```

Alternatively, you can manually create the environment using `env.yml`:

```sh
$ mamba env create -f env.yml  # Or use conda instead of mamba
```

Activate the environment:
```sh
$ mamba activate flim-env  # Replace with `conda activate flim-env` if using Conda
```

## Building the Project
Flim uses CMake for building. To build the project, run:

```sh
$ mkdir -p build && cd build
$ cmake ..
$ make -j$(nproc)
```


### Building only the mesh / function core

`flim_fvm` (3D mesh + function language) and its tests only need Kokkos:

```sh
$ cmake -S . -B build -DFLIM_BUILD_RENDERER=OFF
$ cmake --build build && ./build/fvm_tests
```

Without conda, the renderer needs the system packages for Vulkan headers,
assimp, glfw and Eigen (Arch: `vulkan-headers assimp glfw eigen shaderc`).
Simulations writing Vulkan buffers from Kokkos (`cloth`, `default`, `lod`)
are skipped when Kokkos has no HIP or CUDA backend.

## Mesh scripts (`simulations/fields`)

Interactive tool to write scripts of fields, matrices and solves over the
elements of a mesh and visualize what they export, in real time. Run it from the build directory (shaders are
loaded from `shaders/`):

```sh
$ ./simulations/fields/fields               # no mesh, empty script
$ ./simulations/fields/fields 20            # 20x20x20 cells in [-1, 1]^3
$ ./simulations/fields/fields 64x64         # 2D grid in [-1, 1]^2
$ ./simulations/fields/fields 40x20x10      # box
$ ./simulations/fields/fields part.msh      # or any loadable mesh file
$ ./simulations/fields/fields 64x64 ../res/heat.flim   # and a script
```

The app opens without a mesh (generate one with `g b` or Properties >
Mesh source, open one with `Ctrl+O`) and with the script paused: nothing
runs until Run (`Enter`). Scripts are `.flim` text files: Open / Save /
Save as in the Script panel (`g o`, `g w`, `g W`). `res/heat.flim` is a demo
(geometry exports and the heat equation).

The window follows ParaView's layout: menu bar and toolbar on top, Pipeline
Browser, View, Properties and Information panels on the left, script editor
and Time panel under the render view (all dockable, layout saved in
`fields_layout.ini`; View > Reset layout restores it). The render view shows
a color legend and the orientation axes.

### Keyboard (vim like)

The app is in NORMAL mode: keys run actions, and key sequences such as `g c`
work as in vim. Typing in a text field is INSERT mode (`i` jumps into the
editor), `Esc` goes back to NORMAL and keeps the text. `Ctrl+Space` (or `:`)
opens a command palette with every action, fuzzy searched; actions taking a
value (time, clip position, range, box size...) prompt for it there. `?` shows
every shortcut. The main ones:

| keys | action |
|---|---|
| `w a s d`, `space`/`shift`, `h j k l` | move / look (2D: pan, zoom, pan) |
| `x y z` (`X Y Z`) | view from +axis (-axis); twice: the other side |
| `v` / `r` / `g i` | 2D (parallel projection) / reset camera / isometric |
| `n` / `p` | next / previous export |
| `Enter` / `Esc` / `g s` | run the script again / pause it / resume it |
| `t` / `,` `.` / `0` `$` | play / previous, next frame / first, last frame |
| `e` `m` `u` | cell edges, colormap, rescale range |
| `g U` | color range over all frames / current frame only |
| `c` `[` `]` `g c` `g f` | clip plane, move it, axis, flip |
| `Ctrl+O`, `g b` | open a mesh file (palette browser), generate a box |
| `g o`, `g w`, `g W` | open a script (from `res/`), save it, save it as |
| `\` , `g1`..`g6` | hide all panels, toggle one panel |
| `g d` | dark / light theme (saved with the layout) |

Caps Lock also acts as Escape when the session's XKB options remap it
(`caps:escape`, `caps:swapescape`, read from `XKB_DEFAULT_OPTIONS` or
Hyprland's `input:kb_options`): GLFW reports keys by their physical position,
so the remap alone does not reach the app. The palette's "Caps Lock acts as
Escape" overrides the detection.

### Meshes

Generated or loaded at runtime (Properties > Mesh source, `Ctrl+O`):
- box: Cartesian grid with any amount of cells and bounds, 3D or 2D (in the
  z = 0 plane, shown in the 2D view from +Z; `g b` with 2 numbers: `nx ny`),
- Gmsh `.msh` (ASCII 2.2 or 4.1): tetrahedra, hexahedra, prisms and pyramids
  (high order elements are reduced to their corners),
- VTK legacy `.vtk` (ASCII or binary; unstructured grids in the 4.2 or 5.1
  layout, structured points / grids, rectilinear grids) and XML `.vtu`
  (ascii, base64 or appended data, zlib compressed when zlib is found).
  Same 3D cells as Gmsh, voxels and quadratic cells included; 2D cells are
  skipped and polyhedra are rejected,
- any surface format read by assimp (obj, stl, ply, fbx, gltf...): the
  inside of the closed surface is voxelized into hexahedra.

### Scripts

The editor holds a script. It runs top to bottom, once, when Run (`Enter`)
is pressed, then again at every edit (`Esc` pauses it), a few statements per frame so the
window stays responsive. Control flow and scalar variables are on the host;
fields are Kokkos views in the default memory space (the GPU with a CUDA or
HIP Kokkos) and every statement on a whole field is a parallel kernel: there
is no loop over elements in the script, the parallelism is in the operators.
`g?` shows the syntax.

```
let dt = 0.01                                  // scalar variable
fn wave(cell c) = sin(3 * x(c)) * cos(3 * y(c)) // function of element indices
fn volume() = sum(cell k : vol(k))             // no index: a single value
field u(cell c) = exp(-20 * (x(c)^2 + y(c)^2)) // one value per cell
field u_old = u                                // copy (also of a function)
u(cell c) = 2 * u(c)                           // set from the current values
matrix A = assemble(r, u)                      // d r(i) / d u(j)
field x = solve(A, b)                          // A x = b
field y = A * x
solve r for u                                  // r(u) = 0 (Newton)
if volume() > 1 { ... } else if ... { ... } else { ... }
for n in 0..100 { ... }                        // n = 0 .. 99
export u as temperature at n * dt              // to the viewer
print "total", volume(), u                     // to the console
```

Functions take element indices (`cell`, `face`, `edge` or `node`), like the
FVMcpp lambdas, read the fields and the variables, and sums iterate over
neighbouring elements:

```
fn lap(cell c) = sum(cell k in c : wave(k) - wave(c))
fn fw(face f)  = sum(cell k in f : wave(k)) / sum(cell k in f : 1)
fn ew(edge e)  = sum(node n in e : x(n)) * length(e)
```

Conditions give 1 or 0: `< <= > >= == !=`, `&&`/`and`, `||`/`or`, `!`/`not`
(`!` binds like `-`, `not` applies to a whole comparison), with `if(c, a, b)`.
Applied to vectors they work per component (a scalar applies to every
component), `all(v)` / `any(v)` reduce to a scalar:

```
fn inside(cell c) = x(c)^2 + y(c)^2 < 0.25 and z(c) > 0
fn clamped(cell c) = if(bary(c) > 0, bary(c), 0)      // bary(i): position
fn corner(cell c) = all(bary(c) > 0.5)
```

Edges are the 1D items: in 3D the segments of the face polygons (with
`length` and `tangent`), in 2D the faces themselves (same ids), in 1D the
cells.

### Matrices and solves

`assemble(r, u)` takes a scalar function r with one index and a scalar
field u. The structure of the matrix comes from the sums of r (which
elements of u each r(i) reads), computed once on the host with a coloring
of the columns; the values are central finite differences of r, all the
columns of a color at once, on the device (exact for an r linear in u).
`solve(A, b)` is BiCGSTAB with a Jacobi preconditioner, starting from the
current values of the target. `solve r for u` is Newton with the assembled
matrix. An r reading u in a whole-mesh sum is rejected (every row would
depend on every element).

There are no built-in differential operators: they are functions, written
for each field. Heat equation, implicit Euler, two point fluxes:

```
fn du(face f) = sum(cell k in f : -u(k) * normal(f, k))         // (u1 - u0) n
fn dx(face f) = sum(cell k in f : -dot(bary(k), normal(f, k)))  // (x1 - x0) . n
fn grad_u(face f) = if(boundary(f), vec(0, 0, 0), du(f) / dx(f))
fn flux(face f) = 0.05 * grad_u(f)
fn div_flux(cell c) = sum(face f in c : area(f) * dot(flux(f), normal(f, c))) / vol(c)
fn heat(cell c) = (u(c) - u_old(c)) / dt - div_flux(c)
for n in 1..101 {
  u_old = u
  solve heat for u
  export u as temperature at n * dt
}
```

The demo script and the syntax help also give a Dirichlet boundary and
upwind advection. On a 20^3 grid a heat step takes ~30 ms (OpenMP).

### Exports and time

`export X` sends a field, a function or a variable to the viewer under the
name X; `export X as name at t` under another name, at time t. Each name
keeps one frame per time, sorted, and exporting the same name at the same
time replaces the frame. The Pipeline Browser lists the exports (`n` / `p`
or the toolbar pick the displayed one), the timeline and Play go through its
frames, and new frames are followed while the script runs. Fields are drawn
on the mesh: scalars as colors, vectors as arrows, edge values as tubes, on
2D meshes the cells, and face (= edge) values as segments. Single values are
shown at the time displayed. The automatic color range covers every frame by
default, so a color keeps its meaning through time; untick "All frames" (or
`g U`) to rescale at each frame. The fields that are not exported are listed,
folded, under "debug" in the Pipeline Browser: selecting one shows its
current values. The Time panel shows the run (current line,
the last solve) and the `print` console.

`FIELDS_SCRIPT="n n <CR> c"` feeds keys to the app at startup, for automated
checks.

### Code layout
- `src/fvm/mesh`: the FVMcpp mesh, extended to 3D (polygon faces, polyhedral
  cells, edges), built on the host; `mesh_io` builds meshes from cell lists,
  reads Gmsh files and voxelizes surfaces; `vtk_io` reads VTK files.
- `src/api/fvm/mesh_loader`: file loading (assimp for surfaces).
- `src/fvm/expr`: parser (scripts), compiler of the expressions to a stack
  bytecode interpreted by a Kokkos kernel (calls are inlined, whole-mesh sums
  that do not depend on an outer index are hoisted into a `parallel_reduce`),
  `sparse` (matrix structure, assembly, BiCGSTAB), `script` (the runtime:
  statements, fields, matrices, exports).
- `src/api/fvm/field_view`: rendering. Exported frames are Kokkos views,
  copied to host mirrors and then to mapped Vulkan buffers (no interop yet).
- `simulations/fields`: the application (`app` state, `actions` keys and
  palette, `panels` layout, `theme`).

## Contributing
Feel free to open issues or submit pull requests to improve Flim!


## Notes

If facing an issue with libpthread on archlinux while trying to compile the project, please check https://bbs.archlinux.org/viewtopic.php?id=244500.
