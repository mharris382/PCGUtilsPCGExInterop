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

PCGEx filters as a selector of any domain. One node, in the palette three times: `SelectorEx | By Filters (Voxel)`,
`(DynMesh)` and `(GC)`. **Domain** on the node says which, and so what comes out: a Voxel Selector, a DynMesh
Selector or a GC Selection. It is a PCGUtils point selector (`Docs/PCGUtilsSelectors.md` in PCGUtils), so it has the
domain's conversion settings (cell, edge, triangle or piece points; the Match rule) and Invert.

Input pin `Filters` (required): PCGEx point, data or group filters, ANDed in PCGEx order as Uber Filter runs them.

**Automatic insertion.** Drag a wire from any PCGEx point, data or group filter (a `Filter :` node's output) onto a
Voxel Selector, DynMesh Selector or GC Selection pin of any PCGUtils node: the node is inserted between them, set to
that pin's domain. The module registers this with PCGUtils' conversion registry at startup.

What the filters see, per element: the points the domain's conversion makes, with **$Position** in world space,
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

## Removed: the noise nodes (2026-11-30)

`PainterEx | Noise`, `PointEx | Assign Value From Noise` and `Filter : Shaped Noise` (with their shared noise
shaping code and tests) were removed. They stopped compiling against the PCGEx Noise3D API of 2026-11-30
(`GenerateParallel`, `GetVector4` and the weights array changed) and never worked correctly. They are to be
rebuilt against the new API; the last version is in git at commit `df3dca0`. A graph that used one shows a
missing node.
