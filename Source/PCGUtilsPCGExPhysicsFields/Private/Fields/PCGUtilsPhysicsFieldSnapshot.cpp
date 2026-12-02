// Copyright Max Harris

#include "Fields/PCGUtilsPhysicsFieldSnapshot.h"

#include "EngineUtils.h"
#include "Engine/World.h"
#include "Field/FieldSystemComponent.h"
#include "Field/FieldSystemNodes.h"
#include "Field/FieldSystemObjects.h"
#include "GameFramework/Actor.h"
#include "PhysicsField/PhysicsFieldComponent.h"
#include "UObject/UnrealType.h"

namespace PCGUtilsPhysicsFields
{
	EFieldPhysicsType ToPhysicsType(const EPCGUtilsFieldVectorTarget Target)
	{
		switch (Target)
		{
		case EPCGUtilsFieldVectorTarget::LinearVelocity: return EFieldPhysicsType::Field_LinearVelocity;
		case EPCGUtilsFieldVectorTarget::LinearForce: return EFieldPhysicsType::Field_LinearForce;
		case EPCGUtilsFieldVectorTarget::AngularVelocity: return EFieldPhysicsType::Field_AngularVelociy;
		case EPCGUtilsFieldVectorTarget::AngularTorque: return EFieldPhysicsType::Field_AngularTorque;
		}
		return EFieldPhysicsType::Field_None;
	}

	namespace
	{
		void Walk(const FFieldNodeBase* Node, FGraphTraits& Traits, const int32 Depth)
		{
			if (!Node || Depth > 256)
			{
				return;
			}
			Traits.NumNodes++;

			switch (Node->SerializationType())
			{
			case FFieldNodeBase::FieldNode_FRandomVector:
				Traits.bRandom = true;
				break;
			case FFieldNodeBase::FieldNode_FWaveScalar:
				Traits.bUsesTime = true;
				break;
			case FFieldNodeBase::FieldNode_FSumScalar:
				{
					const FSumScalar* Sum = static_cast<const FSumScalar*>(Node);
					Walk(Sum->ScalarRight.Get(), Traits, Depth + 1);
					Walk(Sum->ScalarLeft.Get(), Traits, Depth + 1);
					break;
				}
			case FFieldNodeBase::FieldNode_FSumVector:
				{
					const FSumVector* Sum = static_cast<const FSumVector*>(Node);
					Walk(Sum->Scalar.Get(), Traits, Depth + 1);
					Walk(Sum->VectorRight.Get(), Traits, Depth + 1);
					Walk(Sum->VectorLeft.Get(), Traits, Depth + 1);
					break;
				}
			case FFieldNodeBase::FieldNode_FCullingField:
				// The output type tells which instantiation this is, as the engine's own serializer does.
				switch (Node->Type())
				{
				case FFieldNodeBase::EField_Float:
					{
						const FCullingField<float>* C = static_cast<const FCullingField<float>*>(Node);
						Walk(C->Culling.Get(), Traits, Depth + 1);
						Walk(C->Input.Get(), Traits, Depth + 1);
						break;
					}
				case FFieldNodeBase::EField_Int32:
					{
						const FCullingField<int32>* C = static_cast<const FCullingField<int32>*>(Node);
						Walk(C->Culling.Get(), Traits, Depth + 1);
						Walk(C->Input.Get(), Traits, Depth + 1);
						break;
					}
				case FFieldNodeBase::EField_FVector:
					{
						const FCullingField<FVector>* C = static_cast<const FCullingField<FVector>*>(Node);
						Walk(C->Culling.Get(), Traits, Depth + 1);
						Walk(C->Input.Get(), Traits, Depth + 1);
						break;
					}
				default:
					Traits.bUnknownNode = true;
					break;
				}
				break;
			case FFieldNodeBase::FieldNode_FConversionField:
				if (Node->Type() == FFieldNodeBase::EField_Float)
				{
					Walk(static_cast<const FConversionField<int32, float>*>(Node)->InputField.Get(), Traits, Depth + 1);
				}
				else if (Node->Type() == FFieldNodeBase::EField_Int32)
				{
					Walk(static_cast<const FConversionField<float, int32>*>(Node)->InputField.Get(), Traits, Depth + 1);
				}
				else
				{
					Traits.bUnknownNode = true;
				}
				break;
			case FFieldNodeBase::FieldNode_FUniformInteger:
			case FFieldNodeBase::FieldNode_FRadialIntMask:
			case FFieldNodeBase::FieldNode_FUniformScalar:
			case FFieldNodeBase::FieldNode_FRadialFalloff:
			case FFieldNodeBase::FieldNode_FPlaneFalloff:
			case FFieldNodeBase::FieldNode_FBoxFalloff:
			case FFieldNodeBase::FieldNode_FNoiseField:
			case FFieldNodeBase::FieldNode_FUniformVector:
			case FFieldNodeBase::FieldNode_FRadialVector:
			case FFieldNodeBase::FieldNode_FRotatedRadialVector:
			case FFieldNodeBase::FieldNode_FReturnResultsTerminal:
				break;
			default:
				Traits.bUnknownNode = true;
				break;
			}
		}
	}

	FGraphTraits InspectGraph(const FFieldNodeBase* Root)
	{
		FGraphTraits Traits;
		Walk(Root, Traits, 0);
		return Traits;
	}

	FFieldSnapshot::FFieldSnapshot(const EFieldPhysicsType InPhysicsType)
		: PhysicsType(InPhysicsType)
	{
	}

	bool FFieldSnapshot::AddCommand(const FFieldSystemCommand& InCommand, const FString& InLabel, const ECommandOrigin InOrigin, const bool bAllowRandom, FString& OutReason)
	{
		if (!InCommand.RootNode.IsValid())
		{
			OutReason = FString::Printf(TEXT("%s: the command has no root node."), *InLabel);
			return false;
		}
		if (InCommand.PhysicsType != PhysicsType)
		{
			OutReason = FString::Printf(TEXT("%s: targets %s, not %s."), *InLabel,
				*GetFieldPhysicsName(InCommand.PhysicsType).ToString(), *GetFieldPhysicsName(PhysicsType).ToString());
			return false;
		}
		if (InCommand.RootNode->Type() != FFieldNodeBase::EField_FVector)
		{
			OutReason = FString::Printf(TEXT("%s: the root node is not a vector field (field type %d)."), *InLabel, static_cast<int32>(InCommand.RootNode->Type()));
			return false;
		}

		const FGraphTraits Traits = InspectGraph(InCommand.RootNode.Get());
		if (Traits.bRandom && !bAllowRandom)
		{
			OutReason = FString::Printf(TEXT("%s: contains a Random Vector node, which is neither repeatable nor thread safe; enable Allow Random Fields to sample it anyway."), *InLabel);
			return false;
		}

		FCapturedCommand& Captured = Commands.Emplace_GetRef();
		Captured.Command = MakeUnique<FFieldSystemCommand>(InCommand); // the copy constructor deep-copies nodes and metadata
		Captured.SourceLabel = InLabel;
		Captured.Origin = InOrigin;
		Captured.Traits = Traits;
		return true;
	}

	FVector FFieldSnapshot::EvaluateCommand(const int32 Index, const FVector& Position) const
	{
		const FFieldSystemCommand& Command = *Commands[Index].Command;

		// Private context and scratch per call: nodes push intermediate results onto these arrays.
		TArray<FFieldContextIndex> SampleIndices;
		SampleIndices.Emplace(0, 0);
		TArray<FVector> SamplePositions;
		SamplePositions.Add(Position);
		TArray<FVector> Results;
		Results.Init(FVector::ZeroVector, 1);

		TArray<FVector> VectorScratch;
		TArray<float> ScalarScratch;
		TArray<int32> IntegerScratch;
		TArray<FFieldContextIndex> IndexScratch;
		TArray<FFieldContextIndex> CullingIndices;

		FFieldContext Context(
			TFieldArrayView<FFieldContextIndex>(SampleIndices, 0, 1),
			TFieldArrayView<FVector>(SamplePositions, 0, 1),
			Command.MetaData,
			EvaluationTime,
			VectorScratch, ScalarScratch, IntegerScratch, IndexScratch, CullingIndices);

		TFieldArrayView<FVector> ResultsView(Results, 0, 1);
		static_cast<const FFieldNode<FVector>*>(Command.RootNode.Get())->Evaluate(Context, ResultsView);
		return Results[0];
	}

	FFieldSample FFieldSnapshot::Evaluate(const FVector& Position) const
	{
		FFieldSample Sample;
		const double MinSquared = FMath::Square(FMath::Max(MinContribution, 0.0));
		for (int32 Index = 0; Index < Commands.Num(); Index++)
		{
			const FVector Value = EvaluateCommand(Index, Position);
			if (Value.ContainsNaN() || Value.SizeSquared() <= MinSquared)
			{
				continue;
			}
			Sample.Sum += Value;
			Sample.Contributions++;
		}
		return Sample;
	}

	FString FCaptureReport::Summary() const
	{
		FString Text = FString::Printf(TEXT("%d actor(s), %d field system component(s), %d field node component(s): %d vector command(s) captured, %d skipped for another target."),
			Actors, FieldSystemComponents, FieldNodeComponents, Captured, SkippedOtherTarget);
		for (const FString& Note : Notes)
		{
			Text += TEXT("\n  ") + Note;
		}
		return Text;
	}

	namespace
	{
		void CaptureObjectCommands(const FFieldObjectCommands& Source, const ECommandOrigin Origin, const TCHAR* ListName, const FString& Owner,
			const FCaptureOptions& Options, const int32 ComponentStart, FFieldSnapshot& OutSnapshot, FCaptureReport& OutReport, TSet<const UFieldNodeBase*>& OutUsedRoots)
		{
			for (int32 Index = 0; Index < Source.GetNumCommands(); Index++)
			{
				const FString Label = FString::Printf(TEXT("%s.%s[%d]"), *Owner, ListName, Index);
				const UFieldNodeBase* Root = Source.RootNodes.IsValidIndex(Index) ? Source.RootNodes[Index].Get() : nullptr;
				if (!Root)
				{
					OutReport.Notes.Add(FString::Printf(TEXT("%s: no root node object."), *Label));
					continue;
				}
				OutUsedRoots.Add(Root);

				const EFieldPhysicsType Type = GetFieldPhysicsType(Source.TargetNames[Index]);
				if (Type != OutSnapshot.PhysicsType)
				{
					OutReport.SkippedOtherTarget++;
					continue;
				}

				UFieldSystemMetaData* MetaData = Source.MetaDatas.IsValidIndex(Index) ? Source.MetaDatas[Index].Get() : nullptr;
				// Builds a fresh native graph from the node objects (NewEvaluationGraph); dispatches nothing.
				const FFieldSystemCommand Command = FFieldObjectCommands::CreateFieldCommand(Type, const_cast<UFieldNodeBase*>(Root), MetaData);

				// The same field registered twice on one component (e.g. a construction script that ran again) counts once.
				bool bDuplicate = false;
				for (int32 Existing = ComponentStart; Existing < OutSnapshot.Num() && !bDuplicate; Existing++)
				{
					bDuplicate = *OutSnapshot.GetCommand(Existing).Command == Command;
				}
				if (bDuplicate)
				{
					OutReport.Notes.Add(FString::Printf(TEXT("%s: identical to a field already captured from this component; counted once."), *Label));
					continue;
				}

				FString Reason;
				if (OutSnapshot.AddCommand(Command, Label, Origin, Options.bAllowRandom, Reason))
				{
					OutReport.Captured++;
				}
				else
				{
					OutReport.Notes.Add(Reason);
				}
			}
		}
	}

	void CaptureActor(const AActor* Actor, const FCaptureOptions& Options, FFieldSnapshot& OutSnapshot, FCaptureReport& OutReport)
	{
		check(IsInGameThread());
		if (!Actor)
		{
			return;
		}
		OutReport.Actors++;
		const FString ActorLabel = Actor->GetActorNameOrLabel();

		TSet<const UFieldNodeBase*> UsedRoots;

		TInlineComponentArray<UFieldSystemComponent*> FieldComponents(Actor);
		FieldComponents.Sort([](const UFieldSystemComponent& A, const UFieldSystemComponent& B) { return A.GetName() < B.GetName(); });
		OutReport.FieldSystemComponents += FieldComponents.Num();

		for (const UFieldSystemComponent* Component : FieldComponents)
		{
			const FString Owner = ActorLabel + TEXT(".") + Component->GetName();
			if (Options.bConstructionFields)
			{
				const int32 ComponentStart = OutSnapshot.Num();
				CaptureObjectCommands(Component->BufferCommands, ECommandOrigin::BufferCommand, TEXT("BufferCommands"), Owner, Options, ComponentStart, OutSnapshot, OutReport, UsedRoots);
				CaptureObjectCommands(Component->ConstructionCommands, ECommandOrigin::ConstructionCommand, TEXT("ConstructionCommands"), Owner, Options, ComponentStart, OutSnapshot, OutReport, UsedRoots);
			}
			else
			{
				for (const TObjectPtr<UFieldNodeBase>& Root : Component->BufferCommands.RootNodes) { UsedRoots.Add(Root.Get()); }
				for (const TObjectPtr<UFieldNodeBase>& Root : Component->ConstructionCommands.RootNodes) { UsedRoots.Add(Root.Get()); }
			}
		}

		TInlineComponentArray<UFieldNodeBase*> Nodes(Actor);
		OutReport.FieldNodeComponents += Nodes.Num();
		if (Options.RootMode == EPCGUtilsFieldNodeRootMode::Off || Nodes.IsEmpty())
		{
			return;
		}
		Nodes.Sort([](const UFieldNodeBase& A, const UFieldNodeBase& B) { return A.GetName() < B.GetName(); });

		// Nodes referenced by another node's object properties are inner nodes, not roots.
		TSet<const UFieldNodeBase*> Referenced;
		for (const UFieldNodeBase* Node : Nodes)
		{
			for (TFieldIterator<FObjectPropertyBase> It(Node->GetClass()); It; ++It)
			{
				if (!It->PropertyClass || !It->PropertyClass->IsChildOf(UFieldNodeBase::StaticClass()))
				{
					continue;
				}
				if (const UFieldNodeBase* Child = Cast<UFieldNodeBase>(It->GetObjectPropertyValue_InContainer(Node)))
				{
					Referenced.Add(Child);
				}
			}
		}

		for (UFieldNodeBase* Node : Nodes)
		{
			const bool bCandidate = Options.RootMode == EPCGUtilsFieldNodeRootMode::TaggedComponents
				? Node->ComponentHasTag(Options.RootComponentTag)
				: (!Referenced.Contains(Node) && !UsedRoots.Contains(Node));
			if (!bCandidate)
			{
				continue;
			}
			// A Return Results terminal only builds inside an operator that expects results; on its own the engine ensures.
			if (Node->IsA<UReturnResultsTerminal>())
			{
				if (Options.RootMode == EPCGUtilsFieldNodeRootMode::TaggedComponents)
				{
					OutReport.Notes.Add(FString::Printf(TEXT("%s.%s: a Return Results node cannot be a graph root."), *ActorLabel, *Node->GetName()));
				}
				continue;
			}

			const FString Label = ActorLabel + TEXT(".") + Node->GetName() + TEXT(" (field node root)");
			TArray<const UFieldNodeBase*> Visited;
			FFieldNodeBase* NativeRoot = Node->NewEvaluationGraph(Visited);
			if (!NativeRoot)
			{
				OutReport.Notes.Add(FString::Printf(TEXT("%s: built no native graph (an input is missing)."), *Label));
				continue;
			}
			if (NativeRoot->Type() != FFieldNodeBase::EField_FVector)
			{
				delete NativeRoot;
				if (Options.RootMode == EPCGUtilsFieldNodeRootMode::TaggedComponents)
				{
					OutReport.Notes.Add(FString::Printf(TEXT("%s: tagged, but it is not a vector field."), *Label));
				}
				continue;
			}

			FFieldSystemCommand Command(OutSnapshot.PhysicsType, NativeRoot); // takes ownership
			UPhysicsFieldComponent::BuildCommandBounds(Command);

			FString Reason;
			if (OutSnapshot.AddCommand(Command, Label, ECommandOrigin::FieldNodeRoot, Options.bAllowRandom, Reason))
			{
				OutReport.Captured++;
			}
			else
			{
				OutReport.Notes.Add(Reason);
			}
		}
	}

	void CaptureWorld(const UWorld* World, const FCaptureOptions& Options, FFieldSnapshot& OutSnapshot, FCaptureReport& OutReport)
	{
		check(IsInGameThread());
		if (!World || Options.ActorTag.IsNone())
		{
			return;
		}

		TArray<const AActor*> Actors;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (IsValid(*It) && It->ActorHasTag(Options.ActorTag))
			{
				Actors.Add(*It);
			}
		}
		Actors.Sort([](const AActor& A, const AActor& B) { return A.GetPathName() < B.GetPathName(); });

		for (const AActor* Actor : Actors)
		{
			CaptureActor(Actor, Options, OutSnapshot, OutReport);
		}
	}
}
