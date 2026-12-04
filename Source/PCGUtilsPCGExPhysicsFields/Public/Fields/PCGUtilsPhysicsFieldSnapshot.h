// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Field/FieldSystem.h"
#include "Field/FieldSystemTypes.h"

#include "PCGUtilsPhysicsFieldSnapshot.generated.h"

class AActor;
class UFieldNodeBase;
class UWorld;

/** The vector physics target a physics field tensor samples. Each maps to one EFieldPhysicsType. */
UENUM(BlueprintType)
enum class EPCGUtilsFieldVectorTarget : uint8
{
	LinearVelocity  UMETA(ToolTip="Fields whose command targets Linear Velocity (Field_LinearVelocity)."),
	LinearForce     UMETA(ToolTip="Fields whose command targets Linear Force (Field_LinearForce). A force used as a flow direction; no mass or acceleration is simulated."),
	AngularVelocity UMETA(ToolTip="Fields whose command targets Angular Velocity (Field_AngularVelociy). This is object spin about an axis, not an orbital flow."),
	AngularTorque   UMETA(ToolTip="Fields whose command targets Angular Torque (Field_AngularTorque)."),
};

/** Which UFieldNodeBase components are read as field graphs when no command was registered for them. */
UENUM(BlueprintType)
enum class EPCGUtilsFieldNodeRootMode : uint8
{
	Off               UMETA(ToolTip="Only registered field commands (construction fields) are sampled."),
	TaggedComponents  UMETA(ToolTip="Field node components carrying the Field Root Component Tag are sampled as vector graphs for the selected target."),
	UnreferencedRoots UMETA(ToolTip="Every vector field node component that no other field node references, and that no registered command already uses, is sampled as a graph for the selected target."),
};

namespace PCGUtilsPhysicsFields
{
	/** Maps a tensor target to the engine's physics type, by name rather than by enum value. */
	PCGUTILSPCGEXPHYSICSFIELDS_API EFieldPhysicsType ToPhysicsType(EPCGUtilsFieldVectorTarget Target);

	/** The targets that push things along the field: Linear Force and Linear Velocity. */
	PCGUTILSPCGEXPHYSICSFIELDS_API bool IsLinearVectorTarget(EFieldPhysicsType Type);

	enum class ECommandOrigin : uint8
	{
		PlayCapture,         // dispatched by a copy of the actor run through BeginPlay in a scratch game world
		BufferCommand,       // UFieldSystemComponent::BufferCommands (Add Construction Field)
		ConstructionCommand, // UFieldSystemComponent::ConstructionCommands
		FieldNodeRoot,       // adapter: a field node component graph with no command
		Synthetic,           // built in C++ (tests)
	};

	/** Facts about a native field graph found by walking it. */
	struct FGraphTraits
	{
		bool bUsesTime = false;     // contains a Wave Scalar: the value depends on Evaluation Time
		bool bRandom = false;       // contains a Random Vector: FMath::RandRange, neither deterministic nor thread safe
		bool bUnknownNode = false;  // contains a node type this walker does not know
		int32 NumNodes = 0;
	};

	PCGUTILSPCGEXPHYSICSFIELDS_API FGraphTraits InspectGraph(const FFieldNodeBase* Root);

	/** One captured command: an owned deep copy, never a pointer into a component's arrays. */
	struct FCapturedCommand
	{
		TUniquePtr<FFieldSystemCommand> Command;
		FString SourceLabel;
		ECommandOrigin Origin = ECommandOrigin::Synthetic;
		FGraphTraits Traits;
	};

	/** Result of evaluating every captured command at one position. */
	struct FFieldSample
	{
		FVector Sum = FVector::ZeroVector; // additive sum of contributing commands
		int32 Contributions = 0;           // commands whose own value exceeded the contribution threshold
	};

	/**
	 * An immutable set of vector field commands for one physics target, evaluated analytically at any position.
	 * Built on the game thread; after that only Evaluate is called, from any thread. Each Evaluate builds its own
	 * field context and scratch arrays, so concurrent calls share nothing mutable (Random Vector graphs excepted:
	 * they are rejected at capture unless explicitly allowed).
	 */
	class PCGUTILSPCGEXPHYSICSFIELDS_API FFieldSnapshot
	{
	public:
		/** Field_None (the default) accepts every linear vector target (Linear Force and Linear Velocity). */
		explicit FFieldSnapshot(EFieldPhysicsType InPhysicsType = EFieldPhysicsType::Field_None);
		FFieldSnapshot(const FFieldSnapshot&) = delete;
		FFieldSnapshot& operator=(const FFieldSnapshot&) = delete;

		EFieldPhysicsType PhysicsType = EFieldPhysicsType::Field_None;

		/** Seconds since command creation passed to the graph (Wave Scalar reads it). Fixed, so results repeat. */
		float EvaluationTime = 0.f;

		/** A command contributes to a probe when its own vector is longer than this. */
		double MinContribution = 1e-3;

		/** Adds a deep copy of InCommand. Fails, with OutReason, when its target or root type does not fit. */
		bool AddCommand(const FFieldSystemCommand& InCommand, const FString& InLabel, ECommandOrigin InOrigin, bool bAllowRandom, FString& OutReason);

		int32 Num() const { return Commands.Num(); }
		const FCapturedCommand& GetCommand(int32 Index) const { return Commands[Index]; }

		/** Value of one command at a position. */
		FVector EvaluateCommand(int32 Index, const FVector& Position) const;

		/** Sum of the contributing commands at a position (the overlap policy is an additive vector sum). */
		FFieldSample Evaluate(const FVector& Position) const;

	private:
		TArray<FCapturedCommand> Commands;
	};

	struct FCaptureOptions
	{
		FName ActorTag;
		bool bConstructionFields = true;
		EPCGUtilsFieldNodeRootMode RootMode = EPCGUtilsFieldNodeRootMode::Off;
		FName RootComponentTag;
		bool bAllowRandom = false;
	};

	/** What a capture found and skipped, for one diagnostic per generation. */
	struct FCaptureReport
	{
		int32 Actors = 0;
		int32 FieldSystemComponents = 0;
		int32 FieldNodeComponents = 0;
		int32 Captured = 0;
		int32 SkippedOtherTarget = 0;
		TArray<FString> Notes;

		FString Summary() const;
	};

	struct FPlayCaptureOptions
	{
		/** How long (game seconds) a copy of an actor is played while it has dispatched no field yet. Covers delayed activation. */
		float MaxPlaySeconds = 5.f;
		bool bAllowRandom = false;
	};

	/**
	 * Game thread. Finds out what each actor sends to Chaos at play, without playing the level: a copy of the actor
	 * (same class, property values and transform) is spawned in a private game world, run through BeginPlay and
	 * ticked, and every field command it dispatches (transient, persistent, construction) is recorded and added to
	 * OutSnapshot. The source actors and their world are not touched; the private world is destroyed afterwards.
	 * Works for any field system actor, whatever builds its fields (construction script, BeginPlay, Tick, Delay).
	 */
	PCGUTILSPCGEXPHYSICSFIELDS_API void CaptureActorsAtPlay(TConstArrayView<const AActor*> Actors, const FPlayCaptureOptions& Options, FFieldSnapshot& OutSnapshot, FCaptureReport& OutReport);

	/** Game thread. Captures one actor's fields into OutSnapshot. */
	PCGUTILSPCGEXPHYSICSFIELDS_API void CaptureActor(const AActor* Actor, const FCaptureOptions& Options, FFieldSnapshot& OutSnapshot, FCaptureReport& OutReport);

	/** Game thread. Captures every actor in World carrying Options.ActorTag, in a stable order (actor path name). */
	PCGUTILSPCGEXPHYSICSFIELDS_API void CaptureWorld(const UWorld* World, const FCaptureOptions& Options, FFieldSnapshot& OutSnapshot, FCaptureReport& OutReport);
}
