#include "app.hh"
#include "api/fvm/mesh_loader.hh"
#include "vulkan/context.hh"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>
#include <imgui_internal.h>

namespace fields {

using Clock = std::chrono::steady_clock;

static double msSince(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// ------------------------------------------------------------------ world --

World::World(Flim::Scene &scene, fvm::Mesh m, std::string name)
    : name(std::move(name)), mesh(std::move(m)),
      evaluator(fvm::DeviceMesh::build(mesh)),
      view(scene, mesh, evaluator.mesh()) {
  lo = {1e300, 1e300, 1e300};
  hi = {-1e300, -1e300, -1e300};
  const int dim = mesh.dimension(); // 2D meshes lie in z = 0
  for (size_t n = 0; n < mesh.geometry.numNodes(); n++)
    for (int d = 0; d < 3; d++) {
      const double p = d < dim ? mesh.geometry.nodes(n, d) : 0.0;
      lo[d] = std::min(lo[d], p);
      hi[d] = std::max(hi[d], p);
    }
  diagonal = std::max(std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) +
                                (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                                (hi[2] - lo[2]) * (hi[2] - lo[2])),
                      1e-9);
}

// --------------------------------------------------------------- programs --

void Program::setEvaluator(const fvm::Evaluator &e) {
  evaluator = &e;
  recompile();
}

namespace {

size_t editDistance(const std::string &a, const std::string &b) {
  std::vector<size_t> row(b.size() + 1);
  for (size_t j = 0; j <= b.size(); j++)
    row[j] = j;
  for (size_t i = 1; i <= a.size(); i++) {
    size_t diagonal = row[0];
    row[0] = i;
    for (size_t j = 1; j <= b.size(); j++) {
      const size_t up = row[j];
      row[j] = std::min({row[j] + 1, row[j - 1] + 1,
                         diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
      diagonal = up;
    }
  }
  return row[b.size()];
}

// The preferred function when it exists, else the one with the closest name
// to it or to the one shown before (a renamed or half typed name)
std::string closestFunction(const std::vector<std::string> &names,
                            const std::string &preferred,
                            const std::string &current) {
  if (names.empty())
    return current;
  for (const std::string &n : {preferred, current})
    if (std::find(names.begin(), names.end(), n) != names.end())
      return n;
  auto distance = [&](const std::string &n) {
    auto d = [&](const std::string &ref) {
      // relative: a short name is not close to everything
      return double(editDistance(n, ref)) / double(std::max(n.size(), ref.size()));
    };
    return std::min(d(preferred), d(current));
  };
  return *std::min_element(names.begin(), names.end(),
                           [&](const std::string &a, const std::string &b) {
                             return distance(a) < distance(b);
                           });
}

} // namespace

void Program::recompile(double delaySeconds) {
  revision++;
  runtime.reset();
  order.clear();
  seenRevision = size_t(-1);
  paused = !autoRun;
  runMs = 0;
  fvm::Script script = fvm::parseScript(source);
  diagnostics = script.errors;
  for (auto &d : fvm::validateDefinitions(script.definitions))
    diagnostics.push_back(d);
  functions.clear();
  for (auto &def : script.definitions) {
    FunctionInfo info{def.name, std::nullopt, def.params.size(), def.line};
    if (!def.params.empty())
      info.location = def.params[0].location;
    functions.push_back(info);
  }
  fieldNames = script.fields;
  startAt = ImGui::GetTime() + delaySeconds;
  if (evaluator)
    runtime = std::make_unique<fvm::Runtime>(*evaluator, std::move(script));
}

bool Program::running() const {
  return runtime && !runtime->finished() && !paused;
}

bool Program::advance(double budgetMs) {
  if (!runtime)
    return false;
  if (running() && ImGui::GetTime() >= startAt) {
    const auto start = Clock::now();
    runtime->run(budgetMs);
    runMs += msSince(start);
  }
  if (runtime->exportsRevision() == seenRevision)
    return false;
  seenRevision = runtime->exportsRevision();
  for (const auto &[name, e] : runtime->exports())
    if (std::find(order.begin(), order.end(), name) == order.end())
      order.push_back(name);
  // sorted by the line of the export statement, then the name
  std::stable_sort(order.begin(), order.end(), [&](const std::string &a, const std::string &b) {
    return runtime->exports().at(a).line < runtime->exports().at(b).line;
  });
  updateMain();
  return true;
}

std::optional<fvm::Diagnostic> Program::runtimeError() const {
  if (!runtime || !diagnostics.empty())
    return std::nullopt;
  return runtime->error();
}

std::vector<std::string> Program::exportNames() const { return order; }

const fvm::Export *Program::find(const std::string &name) const {
  if (!runtime)
    return nullptr;
  auto it = runtime->exports().find(name);
  if (it != runtime->exports().end())
    return &it->second;
  auto f = runtime->field(name);
  if (!f)
    return nullptr;
  fvm::Export &e = debug[name];
  e.name = name;
  e.location = f->location;
  e.type = f->type;
  e.line = 0;
  e.frames.assign(1, fvm::ExportFrame{0.0, *f});
  return &e;
}

bool Program::isExported(const std::string &name) const {
  return runtime && runtime->exports().count(name);
}

std::vector<std::string> Program::debugFields() const {
  std::vector<std::string> res;
  if (runtime)
    for (const auto &name : fieldNames)
      if (!isExported(name) && runtime->field(name))
        res.push_back(name);
  return res;
}

void Program::updateMain() {
  if (preferredName != mainName && find(preferredName)) {
    mainName = preferredName;
    revision++;
    return;
  }
  if (find(mainName) || order.empty())
    return; // keep the name: the run may export it later
  const std::string next = closestFunction(order, preferredName, mainName);
  if (next != mainName) {
    mainName = next;
    revision++;
  }
}

void Program::selectMain(const std::string &name) {
  revision++;
  mainName = name;
  preferredName = name;
}

const FunctionInfo *Program::function(const std::string &name) const {
  for (auto &f : functions)
    if (f.name == name)
      return &f;
  return nullptr;
}

// -------------------------------------------------------------------- app --

extern const char *defaultSource;

App::App(Flim::FlimAPI &api, std::optional<fvm::Mesh> mesh, std::string name)
    : api(api), scene(api.getScene()) {
  if (mesh)
    world = std::make_unique<World>(scene, std::move(*mesh), std::move(name));
  program.source = defaultSource;
  if (world)
    program.setEvaluator(world->evaluator);
  else
    program.recompile();
  // ParaView's default background
  themeClearColor(darkTheme, Flim::context.clearColor);
  scene.camera.lockPitch = 180; // up to straight up / down (half degrees)
  registerActions();
  if (world && world->mesh.dimension() == 2) { // planar mesh: 2D view from +Z
    viewFromAxis(5);
    toggle2D();
  } else if (world)
    isometricView();
}

void App::notify(const std::string &text) {
  message = text;
  messageTime = ImGui::GetTime();
}

void App::frame(float deltaTime) {
  ImGuiIO &io = ImGui::GetIO();

  // Mode: typing in a text field is INSERT, the palette has its own mode
  if (paletteOpen)
    mode = Mode::Palette;
  else if (io.WantTextInput)
    mode = Mode::Insert;
  else
    mode = Mode::Normal;
  scene.camera.controls = mode == Mode::Normal;

  handleKeys();

  drawMenuBar();
  drawToolbar();
  drawStatusBar();
  drawDockspace();
  if (showPanels) {
    if (panelOpen[0])
      drawPipeline();
    if (panelOpen[1])
      drawViewPanel();
    if (panelOpen[2])
      drawProperties();
    if (panelOpen[3])
      drawInformation();
    if (panelOpen[4])
      drawFunctions();
    if (panelOpen[5])
      drawTime();
  }
  drawViewportOverlay();
  drawPalette();
  drawHelp();

  // The scene is projected into the central node of the dock space
  if (io.DisplaySize.x > 0 && io.DisplaySize.y > 0 && viewSize.x > 1 &&
      viewSize.y > 1) {
    scene.camera.viewport =
        Eigen::Vector4f(viewPos.x / io.DisplaySize.x, viewPos.y / io.DisplaySize.y,
                        viewSize.x / io.DisplaySize.x, viewSize.y / io.DisplaySize.y);
  }

  if (fitActive) {
    const auto &cam = scene.camera;
    const bool moved = (cam.transform.position - fitPosition).norm() > 1e-6f ||
                       cam.orthoScale != fitOrthoScale || cam.yaw != fitYaw ||
                       cam.pitch != fitPitch;
    if (moved)
      fitActive = false;
    else if (viewSize.y > 1 && (std::abs(viewSize.x - fitViewSize.x) > 0.5f ||
                                std::abs(viewSize.y - fitViewSize.y) > 0.5f))
      fitCamera(lastFitDirection);
  }

  // The script runs a slice per frame, then playback of the frames
  const size_t framesBefore = frameCount();
  const bool wasLast = step + 1 >= framesBefore;
  const bool debugShown = program.running() && !program.isExported(program.mainName);
  if (program.advance(program.running() ? 25.0 : 0.0) || debugShown) {
    // new frames: follow them while at the end, else stay at the same time
    if (followRun && wasLast && !playing)
      goToStep(lastStep());
    else
      goToTime(shownTime);
    needsDisplay = true;
  }
  if (playing && frameCount() > 1) {
    playAccumulator += deltaTime * playbackRate;
    const size_t steps = static_cast<size_t>(playAccumulator);
    if (steps > 0) {
      playAccumulator -= steps;
      size_t next = step + steps;
      if (next > lastStep())
        next = loop ? 0 : lastStep();
      if (!loop && next == lastStep() && step == lastStep())
        playing = false;
      goToStep(next);
    }
  }
  scanTimeRange(8.0);
  if (needsDisplay)
    refreshDisplay();
}

// ------------------------------------------------------------------- time --

size_t App::frameCount() const {
  const fvm::Export *e = program.mainExport();
  return e ? e->frames.size() : 0;
}

size_t App::lastStep() const {
  const size_t n = frameCount();
  return n == 0 ? 0 : n - 1;
}

void App::goToStep(size_t n) {
  n = std::min(n, lastStep());
  if (n != step)
    needsDisplay = true;
  step = n;
  if (const fvm::Export *e = program.mainExport(); e && n < e->frames.size())
    shownTime = e->frames[n].time;
  followRun = n == lastStep();
}

// The last frame at or before t (the first one if none)
void App::goToTime(double t) {
  const fvm::Export *e = program.mainExport();
  if (!e || e->frames.empty()) {
    step = 0;
    return;
  }
  size_t n = 0;
  while (n + 1 < e->frames.size() && e->frames[n + 1].time <= t + 1e-12 * std::max(1.0, std::abs(t)))
    n++;
  if (n != step)
    needsDisplay = true;
  step = n;
}

std::optional<fvm::Val> App::singleValue(const fvm::Export &e) const {
  if (e.location || e.frames.empty())
    return std::nullopt;
  size_t n = 0;
  while (n + 1 < e.frames.size() && e.frames[n + 1].time <= shownTime + 1e-12)
    n++;
  auto host = Kokkos::create_mirror_view_and_copy(Kokkos::HostSpace(),
                                                  e.frames[n].result.values);
  return host.extent(0) > 0 ? std::optional<fvm::Val>(host(0)) : std::nullopt;
}

void App::refreshDisplay() {
  needsDisplay = false;
  if (!world)
    return;
  const auto start = Clock::now();
  const fvm::Export *e = program.mainExport();
  if (!e || e->frames.empty()) {
    // the previous frame stays shown while a new run has not exported it yet
    if (!program.running())
      world->view.clearResult();
    world->view.refresh();
    return;
  }
  step = std::min(step, lastStep());
  if (e->location)
    world->view.setResult(e->frames[step].result);
  else
    world->view.clearResult();
  world->view.refresh();
  program.lastDisplayMs = msSince(start);
}

void App::scanTimeRange(double budgetMs) {
  if (!world)
    return;
  auto &s = world->view.settings;
  const fvm::Export *e = program.mainExport();
  if (!s.autoRange || !s.rangeOverTime || !e || !e->location)
    return;
  const TimeRangeKey key{program.revision, program.mainName, s.component};
  if (!(key == timeRangeKey)) {
    timeRangeKey = key;
    timeRangeNext = 0;
    s.timeRangeValid = false;
  }
  // Frames only get added or replaced while running: replaced ones are
  // scanned again
  if (program.runtime && program.runtime->exportsRevision() != timeRangeExports) {
    timeRangeExports = program.runtime->exportsRevision();
    if (timeRangeNext > 0 && !program.running())
      timeRangeNext = 0, s.timeRangeValid = false; // a finished run: exact range
  }
  if (timeRangeNext >= e->frames.size())
    return;
  const int component = e->type == fvm::ValueType::Vector ? s.component : 0;
  const auto start = Clock::now();
  do {
    const fvm::Stats st = fvm::Evaluator::stats(e->frames[timeRangeNext++].result, component);
    if (!s.timeRangeValid) {
      s.timeMin = st.min;
      s.timeMax = st.max;
      s.timeRangeValid = true;
    } else {
      s.timeMin = std::min(s.timeMin, st.min);
      s.timeMax = std::max(s.timeMax, st.max);
    }
  } while (timeRangeNext < e->frames.size() && msSince(start) < budgetMs);
  redisplay();
}

void App::redisplay() {
  if (world)
    world->view.refresh();
}

void App::sourceChanged() {
  program.recompile(0.3);
  needsDisplay = true;
}

void App::runScript() {
  if (!world) {
    notify("no mesh: generate one (g b) or open a file (Ctrl+O) first");
    return;
  }
  program.autoRun = true;
  program.restart();
  followRun = true;
  needsDisplay = true;
  notify("running the script");
}

void App::togglePause() {
  if (!program.started() || program.finished()) {
    runScript();
    return;
  }
  program.paused = !program.paused;
  notify(program.paused ? "script paused" : "script resumed");
}

void App::selectFunction(int delta) {
  auto list = program.exportNames();
  if (list.empty())
    return;
  auto it = std::find(list.begin(), list.end(), program.mainName);
  int i = it == list.end() ? 0 : int(it - list.begin());
  i = (i + delta + int(list.size())) % int(list.size());
  program.selectMain(list[i]);
  goToTime(shownTime);
  needsDisplay = true;
  notify("displaying " + list[i]);
}

// ------------------------------------------------------------------- mesh --

void App::switchMesh(fvm::Mesh mesh, std::string name) {
  // The current frame still uses the renderers of the previous world: swap
  // before the next one is recorded
  api.defer([this, mesh = std::move(mesh), name = std::move(name)]() mutable {
    Flim::FieldDisplaySettings settings = this->settings();
    world.reset();
    world = std::make_unique<World>(scene, std::move(mesh), std::move(name));
    settings.clipPosition =
        0.5 * (world->lo[settings.clipAxis] + world->hi[settings.clipAxis]);
    world->view.settings = settings;
    program.setEvaluator(world->evaluator);
    step = 0;
    followRun = true;
    needsDisplay = true;
    if (world->mesh.dimension() == 2) { // planar mesh: 2D view from +Z
      viewFromAxis(5);
      if (!scene.camera.is2D)
        toggle2D();
    } else if (scene.camera.is2D)
      fitCamera(scene.camera.viewDirection());
    else
      isometricView();
    notify("loaded " + world->name);
  });
}

void App::openScript(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    notify("cannot read " + path);
    return;
  }
  std::stringstream text;
  text << in.rdbuf();
  program.source = text.str();
  scriptPath = path;
  scriptDir = fs::path(path).parent_path();
  // A loaded script waits for Run, as at startup
  program.autoRun = false;
  program.recompile();
  needsDisplay = true;
  notify("opened " + fs::path(path).filename().string() + ": Enter runs it");
}

void App::saveScript(const std::string &path) {
  if (path.empty()) {
    notify("no file name");
    return;
  }
  std::ofstream out(path, std::ios::binary);
  out << program.source;
  if (!out) {
    notify("cannot write " + path);
    return;
  }
  scriptPath = path;
  scriptDir = fs::path(path).parent_path();
  notify("saved " + path);
}

void App::loadMesh(const std::string &path) {
  try {
    fvm::Mesh mesh = Flim::loadVolumeMesh(path, voxelResolution);
    meshPath = path;
    loaderError.clear();
    switchMesh(std::move(mesh), fs::path(path).filename().string());
  } catch (const std::exception &e) {
    loaderError = e.what();
    notify(loaderError);
  }
}

void App::generateBox() {
  const int dim = boxDimension == 2 ? 2 : 3;
  for (int d = 0; d < dim; d++)
    if (!(boxMax[d] > boxMin[d])) {
      loaderError = "box: max must be greater than min";
      notify(loaderError);
      return;
    }
  loaderError.clear();
  std::vector<double> from, to;
  std::vector<size_t> cells;
  std::string name = dim == 2 ? "grid " : "box ";
  for (int d = 0; d < dim; d++) {
    from.push_back(boxMin[d]);
    to.push_back(boxMax[d]);
    cells.push_back(size_t(boxCells[d]));
    name += (d ? "x" : "") + std::to_string(boxCells[d]);
  }
  switchMesh(fvm::createCartesianGrid(from, to, cells), name);
}

// ----------------------------------------------------------------- camera --

void App::fitCamera(const Eigen::Vector3f &direction) {
  auto &cam = scene.camera;
  if (!world)
    return;
  const World &w = *world;
  const Eigen::Vector3f lo(w.lo[0], w.lo[1], w.lo[2]), hi(w.hi[0], w.hi[1], w.hi[2]);
  const Eigen::Vector3f center = 0.5f * (lo + hi), extent = hi - lo;
  const float diagonal = std::max(float(w.diagonal), 1e-6f);
  const Eigen::Vector3f d = direction.normalized();
  // Perspective: 90 degree field of view, the bounding sphere fits
  cam.lookFrom(center - d * diagonal * 0.9f, d);
  cam.near = diagonal * 1e-3f;
  cam.far = diagonal * 100.0f;
  cam.speed = diagonal * 0.4f;
  // Parallel projection: half height covering the extent across the view
  const Eigen::Vector3f right = cam.transform.right(), up = cam.transform.up();
  auto across = [&](const Eigen::Vector3f &axis) {
    return std::abs(axis.x()) * extent.x() + std::abs(axis.y()) * extent.y() +
           std::abs(axis.z()) * extent.z();
  };
  const float aspect = viewSize.y > 1 ? viewSize.x / viewSize.y : 1.6f;
  cam.orthoScale = 0.55f * std::max(across(up), across(right) / aspect);
  cam.minOrthoScale = diagonal * 1e-4f;
  cam.maxOrthoScale = diagonal * 100.0f;
  lastFitDirection = direction;
  fitActive = true;
  fitViewSize = viewSize;
  fitPosition = cam.transform.position;
  fitOrthoScale = cam.orthoScale;
  fitYaw = cam.yaw;
  fitPitch = cam.pitch;
}

void App::isometricView() {
  axisView = 0;
  scene.camera.is2D = false;
  fitCamera(-Eigen::Vector3f(0.6f, 0.55f, 0.72f));
}

void App::resetCamera() { fitCamera(scene.camera.viewDirection()); }

// 1..6: from +X, -X, +Y, -Y, +Z, -Z (looking toward the center)
void App::viewFromAxis(int view) {
  static const char *names[] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
  const int axis = (view - 1) / 2;
  const float sign = (view - 1) % 2 == 0 ? 1.0f : -1.0f;
  Eigen::Vector3f dir = Eigen::Vector3f::Zero();
  dir[axis] = -sign;
  axisView = view;
  fitCamera(dir);
  notify(std::string("view from ") + names[view - 1]);
}

void App::toggle2D() {
  auto &cam = scene.camera;
  if (cam.is2D) {
    cam.is2D = false;
    notify("3D view");
    return;
  }
  // 2D: parallel projection along the closest axis
  const Eigen::Vector3f d = cam.viewDirection();
  int axis = 0;
  for (int k = 1; k < 3; k++)
    if (std::abs(d[k]) > std::abs(d[axis]))
      axis = k;
  cam.is2D = true;
  viewFromAxis(1 + 2 * axis + (d[axis] > 0 ? 1 : 0));
  notify("2D view (parallel projection): WASD / HJKL pan, space / shift zoom");
}

void App::setDarkTheme(bool dark) {
  darkTheme = dark;
  applyTheme(dark);
  themeClearColor(dark, Flim::context.clearColor);
  ImGui::MarkIniSettingsDirty();
}

} // namespace fields
