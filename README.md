# PCGUtils PCGEx Interop

PCGUtilsPCGExInterop provides optional interoperability between PCGUtils and PCGExtendedToolkit (PCGEx).

It depends on both plugins. PCGUtils itself remains independent of PCGExtendedToolkit, and this repository is not part of the standalone PCGUtils Fab distribution.

Target engine: Unreal Engine 5.8.

## Collection Category Handle

`FPCGUtilsCollectionCategoryHandle` (`Collections/PCGUtilsCollectionCategoryHandle.h`) references one category of a PCGEx asset collection, the way `FDataTableRowHandle` references one row of a data table. It holds a soft `Collection` and a `Category` name.

In the Details panel, assigning a collection turns `Category` into a dropdown of the categories that collection's entries use, with None at the top to clear it. A category no entry uses is shown in red, with a tooltip naming the collection. The dropdown re-reads the collection each time it opens, so recategorizing entries in the collection editor shows up without reopening the panel.

From C++, `IsValid()` checks that the collection loads and an entry uses the category, `LoadCollection()` loads it, and `GetCategoryNames(Collection)` returns the sorted category list the dropdown shows.

## SelectEx | By Filters

A DynMesh Selector that selects the vertices passing a stack of PCGEx point or data filters. It replaces
`DynMesh To Points -> Uber Filter -> Select From Vertex IDs` with one node, and works anywhere a Selector does
(Build DynMesh Selection, any process node's Selector pin, Selection to Painter, ...).

Each evaluation turns the mesh's vertices into one point each and runs the filters on them, ANDed in PCGEx order
exactly as Uber Filter runs them:

- **$Position** is the vertex position, converted to world space by the mesh's PCG target actor by default
  (**Positions To World**), so spatial filters such as Inside Path compare against world-space paths.
- **$Color** is the vertex color (white when the mesh has no color overlay).
- **$Rotation** points its Up (Z) axis along the vertex normal (**Rotation From Normal**), so dot and angle filters
  can use `$Rotation.Up`.
- **$Seed** comes from the position, as PCG seeds new points. Every other point property keeps its default.
- The mesh's **@Data** domain is carried over. A filter reads mesh attributes with an explicit `@Data.` selector,
  and data (collection) filters judge the mesh as a whole. There are no point-domain attributes.

**Invert Selection** selects the vertices that fail. The result is a vertex selection; edge and triangle consumers
get it through the standard domain conversion. Cluster (vtx/edge) filters are refused with an error, since a mesh's
vertices are plain points.

PCGEx filters initialize against a PCGEx context, while a Selector runs inside whichever node consumes it. Each
evaluation therefore runs the filters in a short-lived PCGEx context that borrows the consumer's execution source
and node, so target-actor lookups resolve and filter errors land on the consuming node.

Palette family: `SelectEx | `, the PCGEx twin of PCGUtils' `Select | `.

Status (2026-12-01): the node's test configured Numeric Compare through the fields PCGEx deprecated in its shorthand
migration (`OperandBConstant`, `CompareAgainst`, `OperandB`). Those still exist under their old names, so the test
silently compared against 0 and could never have passed; the node itself was never verified working. The test now
writes `Config.OperandBValue` (`Input`, `Constant`, `Attribute`) and requires each field to exist. The node's filter
running moved to the shared `PCGUtilsExFilterRunner`, unchanged in behaviour; existing graphs keep working.

## SelectorEx | By Filters

PCGEx filters as a Selector, the PCGUtils pin type that belongs to no one domain (`Docs/PCGUtilsSelectors.md` in
PCGUtils). One node, in the palette once. Its output goes to a Voxel, DynMesh or GC selector pin through
`Selector | To Voxel`, `To DynMesh` or `To GC`, which the editor inserts when the wire is dropped; that node holds
the domain's conversion settings (cell, edge, triangle or piece points; the Match rule). The node itself has Invert.

Input pin `Filters` (required): PCGEx point, data or group filters, ANDed in PCGEx order as Uber Filter runs them.

**Automatic insertion.** Drag a wire from any PCGEx point, data or group filter (a `Filter :` node's output) onto a
Selector pin and this node is inserted. Drag it onto a Voxel Selector, DynMesh Selector or GC Selection pin of any
PCGUtils node and two nodes are inserted: this one, then the pin's `Selector | To` node. The module registers the
filter to Selector conversion with PCGUtils' conversion registry at startup; the registry chains the rest.

Changed 2026-12-03: the node used to have a Domain setting and three palette entries (`(Voxel)`, `(DynMesh)`,
`(GC)`). A node saved that way now puts out a Selector; reconnect its output wire.

What the filters see, per element: the points the To node's Conversion makes, with **$Position** in world space,
the point's **bounds** and a **$Seed** from the position. Rotation is identity and there are no attributes, so
filters reading attributes or `$Rotation` find nothing. For DynMesh vertex colors, normals or the mesh's @Data, use
`SelectEx | By Filters`.

Errors, each naming the input index: an input that is not a PCGEx filter; a cluster (vtx/edge) filter (they need a
cluster, and are also not offered automatic insertion); no filter connected; no filter initializing against the
points.

Cost: voxel consumers ask about empty cells one at a time, and each such question runs the filter stack on one
point. Prefer it on filled-cell work or small grids.

Tests: `PCGUtils.PCGExInterop.SelectorExByFilters.Conversions`, `.AutoInsert`, `.Selects`, `.Node`.

**Not yet compiled.** Written 2026-12-01 against the checked-out PCGEx headers while this plugin could not be built
in the scratch host (it has no PCGEx). The PCGUtils side (registry, type-info hooks) is compiled and tested.

## Shared filter runner

`PCGUtilsExFilterRunner` (`Filters/PCGUtilsExFilterRunner.h`) runs PCGEx point filters outside a PCGEx node: it
gathers and validates a filter pin (`GatherPointFilters`) and tests a point set (`TestPoints`) in a short-lived PCGEx
context that borrows the consumer's execution source and node. Both By Filters nodes use it.

## Filter : Mesh Occlusion

A PCGEx point filter that passes points whose ray hits the DynMeshes on its **Occluders** pin (**Result** =
Occluded), or points whose ray is clear (Unoccluded). It is the point twin of PCGUtils' Select | By Mesh Occlusion
and uses the same ray tests (`PCGUtilsDynMeshOcclusion::FOccluderSet`). Use it in any PCGEx node that takes
filters, such as Uber Filter.

- **Direction**: a constant (default up) or a per-point vector attribute (`$Rotation.Up` by default). **Flip**
  reverses it. **Direction In Point Space** turns it by each point's rotation.
- **Max Distance**: a constant or a per-point attribute, in world units. 0 means unlimited; negative values are read
  as their magnitude.
- **Origin Offset** starts each ray a little along its direction, so a point lying on an occluder does not hit it.
- **Occluders Are Actor Local** (advanced, on by default) places each occluder by its own target actor.

A point with a zero direction fails. With no occluder triangles the filter follows its **Missing Data** policy. The
node is not cached, because its spatial indexes are built from that run's meshes. Listed as
`PCGEx | Filter : Mesh Occlusion` among the PCGEx filters.

## Tensor : Voxel Air Flow

Wind blowing past voxel sets, as a PCGEx tensor (`PCGEx | Tensor : Voxel Air Flow`, in the PCGEx tensor category
beside `Tensor : Constant`). Plug it into Extrude Tensors, Tensors Transform or anything else with a tensor pin.

Until 2026-12-03 this was the PCGUtils node `Voxel | Air Flow`. The designer asked for a tensor instead, so the node
left PCGUtils and the solver moved here unchanged (`Tensors/PCGUtilsExVoxelAirFlowSolver.h`). **Its two point outputs
are gone**: Flow (one point per air cell with Flow, FlowSpeed, Shelter and SolidDistance) and Cells (the input with
WindExposure and SurfaceFlow). There is no second node that still makes them. To put the flow on the grid's cell
points now, the closest stock node is Tensors Transform with Transform Position off, Rotation set to Align and one
iteration: it turns each point to face the flow, which gives the direction but not the speed. That use was not tested
with this tensor, and no PCGEx node that writes a sampled tensor vector to an attribute was verified. Wind exposure
and surface flow have no replacement. No saved graph in the project, PCGUtils or the example project used the old
node (byte search of every .uasset and .umap, 2026-12-03), so there is no redirect.

Module: `PCGUtilsPCGExDynMeshInterop`, the interop module that already depended on PCGUtilsVoxel; it gained a
dependency on `PCGExElementsTensors`. Classes: `UPCGUtilsExCreateTensorVoxelAirFlowSettings` (node),
`UPCGUtilsExTensorVoxelAirFlowFactory`, `FPCGUtilsExTensorVoxelAirFlowOperation`.

**Pins**, in order:
1. `Voxels` (required, points): the voxel sets the wind blows past. Each set gets its own air box. Where two sets'
   air overlaps, their flows add up and the sample counts both as effectors.
2. `Sources` (optional, points): flow sources, any points (not a voxel set). See below.
3. `Parent Tensor` (optional, advanced): the PCGEx base pin; a tensor whose settings override this one's.

**When it solves.** The node checks its settings when it runs, then the PCGEx provider prepares the tensor and the
air is solved there, once per voxel set, on the node's thread. The result is an immutable snapshot shared by every
operation the consumers create; probes only read it. Nothing is solved per probe.

**What a probe gets.** The probe's world position is turned into the set's air-cell coordinates.
- Outside every set's air box (past Padding), in a solid air cell, in sealed air (inside a hollow shape), or, with
  `Max Distance` above 0, in an air cell more than that many face steps from a solid: **no effect** (an empty sample,
  Effectors 0). A sampler blending only this tensor fails there, so extrusion stops at the edge of the air.
- Otherwise: the flow vector in world axes, times `Potency`; with Normalize on, its direction at `Normalized Length`,
  times Potency. Rotation faces the flow, Effectors is the number of sets that gave a flow, Weight is `Tensor Weight`,
  then the Sampling Mutations (invert, bidirectional, scale). Still air in a reachable cell is a zero vector that still
  counts as one effector.

**Sampling**: `Nearest` (default) reads the air cell the probe is in. `Trilinear` blends the eight air cells around
it; cells that are solid, sealed or past Max Distance are left out and the rest reweighted, so no flow leaks out of a
wall. The probe's own (nearest) cell must still be usable, so both modes give no effect in the same places.

The PCGEx base potency, weight and guide falloff curves are not used: they are sampled by distance to an effector
origin, and a grid has none. Potency here is a plain multiplier, as on `Tensor : Constant`.

**Settings** carried over from the old node, with the same meaning and defaults:
- Grid: the voxel read settings every Voxel node has (Voxel Size, grid transform, chunks, off-grid and duplicate
  points).
- Wind: `Wind` (vector shorthand, Constant or `@Data.Wind`; default (500, 0, 0)), `Wind Space`, `Wake Length`,
  `Wake Strength`, `Turbulence Strength`, `Turbulence Size` (seeded by the node seed).
- Sources: `Force Attribute` (`FlowForce`, Vector), `Force Space` (World or Point), `Outflow Attribute`
  (`FlowOutflow`, Double), `Swirl Attribute` (`FlowSwirl`, Double), `Radius From Bounds`, `Radius Attribute`
  (`FlowRadius`, Double, required when Radius From Bounds is off), `Source Falloff`, `Source Strength`. All four
  attribute names are editable settings; each source point needs at least one of Force, Outflow and Swirl.
- Air: `Air Cell Voxels` (1 to 16), `Solid Fraction`, `Padding`, `Ground At Bottom`, `Max Air Cells`.
- Solve: `Smooth Passes`, `Max Iterations`, `Tolerance`.
- `Max Distance` keeps its meaning (only air within that many face steps of a solid) but now limits where the tensor
  gives a sample, instead of which Flow points come out.

Dropped with the outputs: `Output Space` (a tensor is always in world axes) and every output attribute name and
toggle (Flow, Speed, Shelter, Solid Distance, Exposure, Surface Flow). New: `Tensor Weight`, `Potency`, `Sampling
Mutations`, `Sampling`, `Normalize` / `Normalized Length`.

**The solve** (unchanged from the PCGUtils node; potential flow plus a wind shadow on a staggered grid of air cells):
1. **Air box.** The set's cell bounds cut into air cells of `Air Cell Voxels` voxels per side, plus `Padding` air
   cells on every side. With `Ground At Bottom` the box stops at the lowest cells and its floor is a wall. An air cell
   is solid when more than `Solid Fraction` of its voxels are filled (default 0: any filled voxel). Over `Max Air
   Cells` is an error naming the box size.
2. **Sealed air.** Air that cannot be reached from the open edge of the box is still.
3. **Wind shadow.** From each air cell the solver marches upwind up to `Wake Length` steps; hitting a solid at step s
   gives `Shelter = 1 - (s - 1) / Wake Length`.
4. **Starting wind.** `Wind * (1 - Wake Strength * Shelter)` plus optional curl-noise turbulence, plus source pushes
   and swirls.
5. **Smoothing.** `Smooth Passes` of a 1-2-1 blur per axis over moving air.
6. **Solve.** Face velocities from the cells; faces touching a solid or the floor are closed. A pressure solve
   (conjugate gradient, Jacobi preconditioner, pressure 0 outside the box) removes every source and sink, except the
   sources' Outflow, which goes into its right-hand side. It stops at `Tolerance` or `Max Iterations`, with a graph
   warning in that case. Cell velocity is the mean of its two faces per axis.

Sources: `FlowForce` is a push (fan, jet) added to the starting air; `FlowOutflow` is air made (vent) or taken away
(suction), as the outward speed at the radius, fed into the solve so it really leaves through the box edges;
`FlowSwirl` turns the air about the point's up axis, counter-clockwise from above for positive values. Reach is the
point's largest scaled half-size, or `FlowRadius`; falloff Smooth, Linear or Constant.

**Errors**, each naming the setting, its value and the constraint: Air Cell Voxels outside 1 to 16; Solid Fraction
outside [0, 1); a negative Padding, Wake Length, Turbulence Strength, Smooth Passes, Max Iterations, Tolerance or Max
Distance; Wake Strength outside 0 to 1; Turbulence Size not above 0 while turbulence is on; Max Air Cells below 1;
Normalized Length negative while Normalize is on; Force, Outflow or Swirl Attribute set to None; Radius Attribute set
to None while Radius From Bounds is off. Then, per input: no data on Voxels; data that is not points; any voxel
contract break (from the shared grid reader); a missing or mistyped `@Data.Wind` in @Data mode; zero wind with
nothing on Sources; an air box over Max Air Cells. Per source input: none of the three effect attributes; a point
with zero bounds radius; a missing, mistyped or non-positive radius attribute; mistyped effect attributes. A solve
that hits Max Iterations is a warning, not an error. An empty voxel set is skipped.

Memory: about 60 bytes per air cell while solving; the kept snapshot holds about 17 bytes per air cell (state,
velocity, shelter), plus 4 with Max Distance on.

Tests (`PCGUtils.PCGExInterop.VoxelAirFlow.*`): `GoesAroundSolids`, `ShadowsSealedAirAndFloor`,
`CoarseCellsDistanceAndTurbulence`, `Errors`, `SourcesPushVentAndSwirl` and `SourceErrors` are the six old
`PCGUtils.Voxel.AirFlow.*` tests on the same fixtures, reading the solved field instead of Flow points (their
exposure checks went with the Cells output; the clashing-output-names case went with the output names). `Sampling`
(inside, outside, solid, sealed, nearest, trilinear, potency, normalize, two sets, the stock PCGEx sampler) and `Node`
(pin order, title, every attribute-name setting editable with a tooltip) are new. The interop palette test
(`PCGUtils.Palette.PCGExDynMeshInterop`) checks the title and category. The old `PCGUtilsPerf.Voxel.AirFlow.Timings`
benchmark was removed and not replaced; its last figures were 2.7 s for a 1.3M-cell terrain at one voxel per air cell
(Development build).

## Removed: the noise nodes (2026-11-30)

`PainterEx | Noise`, `PointEx | Assign Value From Noise` and `Filter : Shaped Noise` (with their shared noise
shaping code and tests) were removed. They stopped compiling against the PCGEx Noise3D API of 2026-11-30
(`GenerateParallel`, `GetVector4` and the weights array changed) and never worked correctly. They are to be
rebuilt against the new API; the last version is in git at commit `df3dca0`. A graph that used one shows a
missing node.
