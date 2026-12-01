// Copyright Max Harris

#include "Selections/PCGSelectExByFilters.h"

#include "Async/ParallelFor.h"
#include "Core/PCGExPointFilter.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/PCGUtilsDynMeshAttributeHelpers.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Filters/PCGUtilsExFilterRunner.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "UObject/StrongObjectPtr.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGExFilterCommon.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "Target/PCGUtilsPainterSampling.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGSelectExByFilters"

namespace PCGSelectExByFiltersPrivate
{
	/**
	 * The filters run in a short-lived PCGEx context that borrows the consumer's execution source and node
	 * (PCGUtilsExFilterRunner): target-actor lookups resolve, and filter errors land on the node that evaluated the
	 * Selector.
	 */
	class FSelectExByFiltersOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FSelectExByFiltersOperation(const UPCGSelectExByFiltersFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			using namespace UE::Geometry;

			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext) || !Factory)
			{
				return false;
			}

			const FDynamicMesh3& Mesh = InSelectionContext.Mesh;
			TArray<int32> VertexIDs;
			VertexIDs.Reserve(Mesh.VertexCount());
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				VertexIDs.Add(VertexID);
			}
			Passed.Init(false, Mesh.MaxVertexID());
			if (VertexIDs.IsEmpty())
			{
				return true;
			}

			// A Selector built without a consumer (tests, previews) has no target actor to place the mesh by.
			const FTransform MeshToPoints = Factory->bPositionsToWorld && Context
				? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, InSelectionContext.MeshData, true)
				: FTransform::Identity;

			// Held for the run: evaluation may be on a worker of a parallel node, so allocate as those do.
			const TStrongObjectPtr<UPCGPointArrayData> Points(PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context));
			if (!Points)
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("NoPoints", "SelectEx | By Filters could not create the vertex points it filters."), Context);
				return false;
			}
			FillPoints(*Points, Mesh, InSelectionContext.MeshData, VertexIDs, MeshToPoints);

			TArray<int8> Results;
			if (!PCGUtilsExFilterRunner::TestPoints(Context, Factory->Filters, Points.Get(), LOCTEXT("SelectExTitle", "SelectEx | By Filters"), Results)
				|| Results.Num() != VertexIDs.Num())
			{
				return false;
			}
			for (int32 Index = 0; Index < VertexIDs.Num(); ++Index)
			{
				Passed[VertexIDs[Index]] = Results[Index] != 0;
			}
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return Passed.IsValidIndex(ElementID) && Passed[ElementID];
		}

	private:
		/** One point per vertex, in VertexIDs order, carrying the mesh's @Data domain. */
		void FillPoints(UPCGPointArrayData& Points, const UE::Geometry::FDynamicMesh3& Mesh, const UPCGDynamicMeshData* MeshData,
			const TArray<int32>& VertexIDs, const FTransform& MeshToPoints) const
		{
			const FPCGMetadataDomain* SourceDomain = MeshData && MeshData->ConstMetadata()
				? MeshData->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
			FPCGMetadataDomain* PointsDomain = Points.MutableMetadata()
				? Points.MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
			if (SourceDomain && PointsDomain)
			{
				PointsDomain->Initialize(FPCGMetadataDomainInitializeParams(SourceDomain));
			}

			const UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryColors() : nullptr;
			// The Painter sample builder is the module's one definition of a vertex's world position and normal.
			const FPCGUtilsPainterSampleBuilder Samples(Mesh, MeshToPoints);

			Points.SetNumPoints(VertexIDs.Num());
			auto Transforms = Points.GetTransformValueRange();
			auto PointColors = Points.GetColorValueRange();
			auto Seeds = Points.GetSeedValueRange();
			ParallelFor(VertexIDs.Num(), [&](int32 Index)
			{
				const int32 VertexID = VertexIDs[Index];
				const FPCGUtilsDynMeshPainterSample Sample = Samples.MakeSample(VertexID);
				const FQuat Rotation = Factory->bRotationFromNormal
					? FRotationMatrix::MakeFromZ(Sample.WorldNormal).ToQuat() : FQuat::Identity;
				Transforms[Index] = FTransform(Rotation, Sample.WorldPosition);
				PointColors[Index] = Colors && Colors->ElementCount() > 0
					? FVector4(PCGUtilsDynMeshAttributeHelpers::GetVertexColor(Mesh, *Colors, VertexID, FVector4f::One()))
					: FVector4::One();
				Seeds[Index] = PCGHelpers::ComputeSeedFromPosition(Sample.WorldPosition);
			});
		}

		TObjectPtr<const UPCGSelectExByFiltersFactoryData> Factory;
		TBitArray<> Passed;
	};
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGSelectExByFiltersFactoryData::CreateNativeOperationInternal() const
{
	return MakeShared<PCGSelectExByFiltersPrivate::FSelectExByFiltersOperation>(this);
}

void UPCGSelectExByFiltersFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	// The filter definitions are inputs, so the provider records them as data dependencies of this factory.
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		bool bWorld = bPositionsToWorld;
		bool bNormal = bRotationFromNormal;
		Ar << bWorld;
		Ar << bNormal;
	}
}

#if WITH_EDITOR
FText UPCGSelectExByFiltersProviderSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "SelectEx | By Filters");
}

FText UPCGSelectExByFiltersProviderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects the vertices that pass the connected PCGEx point or data filters (ANDed, as in Uber Filter). Each "
		"vertex is filtered as a point: $Position (world space by default), $Color from vertex color, $Rotation Up "
		"along the normal, and the mesh's @Data domain. Read mesh attributes with an explicit @Data. selector.");
}
#endif

const FPCGDataTypeBaseId& UPCGSelectExByFiltersProviderSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGSelectExByFiltersProviderSettings::SourceInputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGExFilters::Labels::SourceFiltersLabel, FPCGExDataTypeInfoFilter::AsId(), true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsDynMeshFactoryData* UPCGSelectExByFiltersProviderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	// Cluster (vtx/edge) filters need a cluster; a mesh's vertices are plain points. Each refusal names its input.
	TArray<TObjectPtr<const UPCGExPointFilterFactoryData>> Filters;
	if (!PCGUtilsExFilterRunner::GatherPointFilters(InContext, PCGExFilters::Labels::SourceFiltersLabel,
		LOCTEXT("SelectExNodeTitle", "SelectEx | By Filters"), Filters))
	{
		return nullptr;
	}

	UPCGSelectExByFiltersFactoryData* Factory = InFactory
		? Cast<UPCGSelectExByFiltersFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGSelectExByFiltersFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Priority = Priority;
	Factory->Filters = MoveTemp(Filters);
	Factory->bPositionsToWorld = bPositionsToWorld;
	Factory->bRotationFromNormal = bRotationFromNormal;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
