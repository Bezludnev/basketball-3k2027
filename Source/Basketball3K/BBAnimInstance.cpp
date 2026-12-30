#include "BBAnimInstance.h"

#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"
#include "BonePose.h"
#include "TwoBoneIK.h"

namespace
{
	// Samples a clip in place: root XY removed, then the per-clip correction (facing + pelvis offset) applied to the root
	void SamplePose(UAnimSequence* Seq, float Time, FPoseContext& Out, const TMap<const UAnimSequence*, FTransform>& Fixes)
	{
		if (!Seq)
		{
			Out.ResetToRefPose();
			return;
		}
		FAnimationPoseData PoseData(Out);
		Seq->GetAnimationPose(PoseData, FAnimExtractContext(double(Time), false));
		const FCompactPoseBoneIndex RootIdx(0);
		if (Out.Pose.IsValidIndex(RootIdx))
		{
			FTransform& Root = Out.Pose[RootIdx];
			Root.SetTranslation(FVector(0.f, 0.f, Root.GetTranslation().Z));
			if (const FTransform* Fix = Fixes.Find(Seq))
			{
				Root = Root * *Fix;
			}
		}
	}

	float SeqLength(const UAnimSequence* Seq)
	{
		return Seq ? FMath::Max(Seq->GetPlayLength(), 0.01f) : 1.f;
	}

	// Reflection across the mannequin's left/right plane (X = 0; the mannequin faces +Y, its right is -X).
	// A rotation conjugated by that reflection keeps its X part and flips Y and Z.
	FQuat ReflectQuat(const FQuat& Q)
	{
		return FQuat(Q.X, -Q.Y, -Q.Z, Q.W);
	}

	FTransform ReflectFix(const FTransform& Fix)
	{
		const FVector T = Fix.GetTranslation();
		return FTransform(ReflectQuat(Fix.GetRotation()), FVector(-T.X, T.Y, T.Z), Fix.GetScale3D());
	}

	/**
	 * Mirrors a local-space pose left/right. In component space every bone takes its partner's motion (relative to the
	 * partner's reference pose), reflected, applied on top of its own reference pose: independent of bone axis conventions.
	 */
	void MirrorPose(FCompactPose& Pose, const TArray<int32>& Partner)
	{
		const int32 N = Pose.GetNumBones();
		TArray<FTransform> CS, RefCS, Out;
		CS.SetNum(N);
		RefCS.SetNum(N);
		Out.SetNum(N);
		for (FCompactPoseBoneIndex B : Pose.ForEachBoneIndex())
		{
			const int32 I = B.GetInt();
			const FCompactPoseBoneIndex P = I == 0 ? FCompactPoseBoneIndex(INDEX_NONE) : Pose.GetParentBoneIndex(B);
			CS[I] = P.IsValid() ? Pose[B] * CS[P.GetInt()] : Pose[B];
			RefCS[I] = P.IsValid() ? Pose.GetRefPose(B) * RefCS[P.GetInt()] : Pose.GetRefPose(B);
		}
		for (int32 I = 0; I < N; ++I)
		{
			const int32 Pi = Partner.IsValidIndex(I) && Partner[I] >= 0 ? Partner[I] : I;
			const FQuat Delta = CS[Pi].GetRotation() * RefCS[Pi].GetRotation().Inverse();
			const FVector T = CS[Pi].GetTranslation();
			Out[I] = FTransform((ReflectQuat(Delta) * RefCS[I].GetRotation()).GetNormalized(), FVector(-T.X, T.Y, T.Z), CS[Pi].GetScale3D());
		}
		for (FCompactPoseBoneIndex B : Pose.ForEachBoneIndex())
		{
			const int32 I = B.GetInt();
			const FCompactPoseBoneIndex P = I == 0 ? FCompactPoseBoneIndex(INDEX_NONE) : Pose.GetParentBoneIndex(B);
			Pose[B] = P.IsValid() ? Out[I].GetRelativeTransform(Out[P.GetInt()]) : Out[I];
		}
	}
}

void FBBAnimProxy::BuildMirrorPartners(const FCompactPose& Pose)
{
	const FBoneContainer& BC = Pose.GetBoneContainer();
	const FReferenceSkeleton& Ref = BC.GetReferenceSkeleton();
	const int32 N = Pose.GetNumBones();
	MirrorPartner.Init(INDEX_NONE, N);
	for (FCompactPoseBoneIndex B : Pose.ForEachBoneIndex())
	{
		const int32 Mesh = BC.MakeMeshPoseIndex(B).GetInt();
		const FString Name = Ref.GetBoneName(Mesh).ToString();
		FString Other;
		if (Name.EndsWith(TEXT("_l"))) Other = Name.LeftChop(2) + TEXT("_r");
		else if (Name.EndsWith(TEXT("_r"))) Other = Name.LeftChop(2) + TEXT("_l");
		int32 Partner = B.GetInt();
		if (!Other.IsEmpty())
		{
			const int32 OtherMesh = BC.GetPoseBoneIndexForBoneName(FName(*Other));
			const FCompactPoseBoneIndex OtherCompact = OtherMesh != INDEX_NONE ? BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(OtherMesh)) : FCompactPoseBoneIndex(INDEX_NONE);
			if (OtherCompact.IsValid())
			{
				Partner = OtherCompact.GetInt();
			}
		}
		MirrorPartner[B.GetInt()] = Partner;
	}
	MirrorPartnerBones = N;
}

void FBBAnimProxy::SampleClip(UAnimSequence* Seq, float Time, bool bMirror, FPoseContext& Out)
{
	if (!bMirror || !Seq)
	{
		SamplePose(Seq, Time, Out, Fixes);
		return;
	}
	// Mirrored: sample the raw pose, mirror it, then root XY removal + the mirrored clip fix
	FAnimationPoseData PoseData(Out);
	Seq->GetAnimationPose(PoseData, FAnimExtractContext(double(Time), false));
	if (MirrorPartnerBones != Out.Pose.GetNumBones())
	{
		BuildMirrorPartners(Out.Pose);
	}
	MirrorPose(Out.Pose, MirrorPartner);
	const FCompactPoseBoneIndex RootIdx(0);
	if (Out.Pose.IsValidIndex(RootIdx))
	{
		FTransform& Root = Out.Pose[RootIdx];
		Root.SetTranslation(FVector(0.f, 0.f, Root.GetTranslation().Z));
		if (const FTransform* Fix = Fixes.Find(Seq))
		{
			Root = Root * ReflectFix(*Fix);
		}
	}
}

void UBBAnimInstance::SetBase(UAnimSequence* A, UAnimSequence* B, float BlendToB, float PlayRate)
{
	BaseA = A;
	BaseB = B;
	BaseBlend = B ? FMath::Clamp(BlendToB, 0.f, 1.f) : 0.f;
	BaseRate = PlayRate;
	bBaseExplicit = false;
	bBaseMirrorA = bBaseMirrorB = false;
}

void UBBAnimInstance::SetBaseAt(UAnimSequence* A, float TimeA, UAnimSequence* B, float TimeB, float BlendToB, bool bMirrorA, bool bMirrorB)
{
	bBaseMirrorA = bMirrorA;
	bBaseMirrorB = bMirrorB;
	BaseA = A;
	BaseB = B;
	BaseBlend = B ? FMath::Clamp(BlendToB, 0.f, 1.f) : 0.f;
	BaseTimeA = TimeA;
	BaseTimeB = TimeB;
	bBaseExplicit = true;
}

void UBBAnimInstance::PlayAction(UAnimSequence* Seq, float BlendIn, float BlendOut, float PlayRate, float StartTime)
{
	if (!Seq)
	{
		return;
	}
	Action = Seq;
	ActionTime = FMath::Clamp(StartTime, 0.f, SeqLength(Seq));
	ActionRate = PlayRate;
	ActionBlendIn = FMath::Max(BlendIn, 0.01f);
	ActionBlendOut = FMath::Max(BlendOut, 0.01f);
	bActionStopping = false;
}

void UBBAnimInstance::StopAction(float BlendOut)
{
	if (Action)
	{
		ActionBlendOut = FMath::Max(BlendOut, 0.01f);
		bActionStopping = true;
	}
}

void UBBAnimInstance::SetArmIK(float Alpha, const FVector& WristL, const FVector& ElbowL, const FVector& WristR, const FVector& ElbowR)
{
	ArmIKAlpha = FMath::Clamp(Alpha, 0.f, 1.f);
	WristTargetCS[0] = WristL;
	ElbowTargetCS[0] = ElbowL;
	WristTargetCS[1] = WristR;
	ElbowTargetCS[1] = ElbowR;
}

void UBBAnimInstance::SetUpper(UAnimSequence* Seq, float Time, float Weight)
{
	Upper = Seq;
	UpperTime = Time;
	UpperWeight = Seq ? FMath::Clamp(Weight, 0.f, 1.f) : 0.f;
}

void UBBAnimInstance::SetClipFix(const UAnimSequence* Seq, const FTransform& Fix)
{
	if (Seq)
	{
		ClipFixes.Add(Seq, Fix);
	}
}

float UBBAnimInstance::GetActionLength() const
{
	return SeqLength(Action);
}

void UBBAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	// Base phase: average of both loop lengths, weighted, so A and B stay in step (left foot with left foot)
	if (BaseA && !bBaseExplicit)
	{
		const float Len = FMath::Lerp(SeqLength(BaseA), BaseB ? SeqLength(BaseB) : SeqLength(BaseA), BaseBlend);
		BasePhase = FMath::Frac(BasePhase + DeltaSeconds * BaseRate / Len);
	}

	if (Action)
	{
		ActionTime += DeltaSeconds * ActionRate;
		const float Len = SeqLength(Action);
		if (!bActionStopping && ActionTime >= Len - ActionBlendOut)
		{
			bActionStopping = true;
		}
		const float Target = bActionStopping ? 0.f : 1.f;
		const float Speed = 1.f / (bActionStopping ? ActionBlendOut : ActionBlendIn);
		ActionWeight = FMath::FInterpConstantTo(ActionWeight, Target, DeltaSeconds, Speed);
		if (bActionStopping && ActionWeight <= 0.f)
		{
			Action = nullptr;
			bActionStopping = false;
		}
	}
	else
	{
		ActionWeight = 0.f;
	}
}

void FBBAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	const UBBAnimInstance* I = CastChecked<UBBAnimInstance>(InAnimInstance);
	BaseA = I->BaseA;
	BaseB = I->BaseB;
	BaseBlend = I->BaseBlend;
	bMirrorA = I->bBaseMirrorA;
	bMirrorB = I->bBaseMirrorB;
	if (I->bBaseExplicit)
	{
		BaseTimeA = FMath::Clamp(I->BaseTimeA, 0.f, SeqLength(I->BaseA));
		BaseTimeB = FMath::Clamp(I->BaseTimeB, 0.f, SeqLength(I->BaseB));
	}
	else
	{
		BaseTimeA = I->BasePhase * SeqLength(I->BaseA);
		BaseTimeB = I->BasePhase * SeqLength(I->BaseB);
	}
	Action = I->Action;
	ActionTime = FMath::Min(I->ActionTime, SeqLength(I->Action));
	ActionWeight = FMath::SmoothStep(0.f, 1.f, I->ActionWeight);
	Style = I->Style;
	ArmIKAlpha = I->ArmIKAlpha;
	Fixes = I->ClipFixes;
	Upper = I->Upper;
	UpperTime = I->Upper ? FMath::Fmod(FMath::Max(I->UpperTime, 0.f), SeqLength(I->Upper)) : 0.f;
	UpperWeight = I->UpperWeight;
	for (int32 i = 0; i < 2; ++i)
	{
		WristTargetCS[i] = I->WristTargetCS[i];
		ElbowTargetCS[i] = I->ElbowTargetCS[i];
	}
}

void FBBAnimProxy::ApplyStyle(FCompactPose& Pose) const
{
	// Component space: the mannequin faces +Y, its right is -X. Forward = -X rotation, to the right = -Y rotation.
	auto Turn = [](float Forward, float Right)
	{
		return FQuat(FVector::YAxisVector, FMath::DegreesToRadians(-Right)) * FQuat(FVector::XAxisVector, FMath::DegreesToRadians(-Forward));
	};
	const FBoneContainer& BC = Pose.GetBoneContainer();
	auto Rotate = [&Pose, &BC](const TCHAR* Bone, const FQuat& Delta)
	{
		const int32 Mesh = BC.GetPoseBoneIndexForBoneName(FName(Bone));
		const FCompactPoseBoneIndex B = Mesh != INDEX_NONE ? BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh)) : FCompactPoseBoneIndex(INDEX_NONE);
		if (!B.IsValid() || B.GetInt() == 0)
		{
			return;
		}
		FQuat Parent = FQuat::Identity;
		for (FCompactPoseBoneIndex P = BC.GetParentBoneIndex(B); P.IsValid(); P = P.GetInt() == 0 ? FCompactPoseBoneIndex(INDEX_NONE) : BC.GetParentBoneIndex(P))
		{
			Parent = Pose[P].GetRotation() * Parent;
		}
		Parent.Normalize();
		Pose[B].SetRotation((Parent.Inverse() * Delta * Parent * Pose[B].GetRotation()).GetNormalized());
	};

	if (!FMath::IsNearlyZero(Style.SpineLean, 0.01f) || !FMath::IsNearlyZero(Style.SpineRoll, 0.01f))
	{
		// Split over two spine bones: a hunch, not a hinge at the hips
		const FQuat Half = Turn(Style.SpineLean * 0.5f, Style.SpineRoll * 0.5f);
		Rotate(TEXT("spine_01"), Half);
		Rotate(TEXT("spine_03"), Half);
	}
	if (!FMath::IsNearlyZero(Style.HeadPitch, 0.01f) || !FMath::IsNearlyZero(Style.HeadRoll, 0.01f))
	{
		const FQuat Half = Turn(Style.HeadPitch * 0.5f, Style.HeadRoll * 0.5f);
		Rotate(TEXT("neck_01"), Half);
		Rotate(TEXT("head"), Half);
	}
}

bool FBBAnimProxy::Evaluate(FPoseContext& Output)
{
	if (!BaseA && !Action)
	{
		Output.ResetToRefPose();
		return true;
	}

	SampleClip(BaseA, BaseTimeA, bMirrorA, Output);
	if (BaseB && BaseBlend > 0.f)
	{
		// FPoseContext's copy constructor allocates an uninitialized pose, it does not copy Output
		FPoseContext PoseA(Output);
		FPoseContext PoseB(Output);
		SampleClip(BaseA, BaseTimeA, bMirrorA, PoseA);
		SampleClip(BaseB, BaseTimeB, bMirrorB, PoseB);
		FAnimationPoseData OutData(Output);
		FAnimationRuntime::BlendTwoPosesTogether(FAnimationPoseData(PoseB), FAnimationPoseData(PoseA), BaseBlend, OutData);
		Output.Pose.NormalizeRotations(); // linear quaternion blends are not unit length
	}

	if (Upper && UpperWeight > 0.f)
	{
		const FBoneContainer& BC = Output.Pose.GetBoneContainer();
		const int32 NumBones = Output.Pose.GetNumBones();
		if (UpperMaskBones != NumBones)
		{
			// Mark spine_01 and every bone below it (arms, head) as "upper body"
			UpperMask.Init(0, NumBones);
			const int32 SpineMesh = BC.GetPoseBoneIndexForBoneName(TEXT("spine_01"));
			const FCompactPoseBoneIndex Spine = SpineMesh != INDEX_NONE ? BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(SpineMesh)) : FCompactPoseBoneIndex(INDEX_NONE);
			if (Spine.IsValid())
			{
				for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
				{
					const FCompactPoseBoneIndex Parent = B.GetInt() == 0 ? FCompactPoseBoneIndex(INDEX_NONE) : BC.GetParentBoneIndex(B);
					UpperMask[B.GetInt()] = (B == Spine) || (Parent.IsValid() && UpperMask[Parent.GetInt()]);
				}
			}
			UpperMaskBones = NumBones;
		}

		FPoseContext PoseUp(Output);
		SamplePose(Upper, UpperTime, PoseUp, Fixes);
		PoseUp.Pose.NormalizeRotations();
		for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
		{
			if (UpperMask[B.GetInt()])
			{
				// Shortest-path slerp (a plain lerp of opposite-hemisphere quaternions collapses to zero -> NaN)
				FTransform& Dst = Output.Pose[B];
				const FTransform& Src = PoseUp.Pose[B];
				Dst.SetTranslation(FMath::Lerp(Dst.GetTranslation(), Src.GetTranslation(), UpperWeight));
				Dst.SetScale3D(FMath::Lerp(Dst.GetScale3D(), Src.GetScale3D(), UpperWeight));
				Dst.SetRotation(FQuat::Slerp(Dst.GetRotation(), Src.GetRotation(), UpperWeight).GetNormalized());
			}
		}
	}

	if (Action && ActionWeight > 0.f)
	{
		FPoseContext PoseBase(Output);
		PoseBase.Pose.CopyBonesFrom(Output.Pose);
		PoseBase.Curve.CopyFrom(Output.Curve);
		FPoseContext PoseAct(Output);
		SamplePose(Action, ActionTime, PoseAct, Fixes);
		FAnimationPoseData OutData(Output);
		FAnimationRuntime::BlendTwoPosesTogether(FAnimationPoseData(PoseAct), FAnimationPoseData(PoseBase), ActionWeight, OutData);
		Output.Pose.NormalizeRotations();
	}

	ApplyStyle(Output.Pose);

	if (ArmIKAlpha > 0.001f)
	{
		static const FName Bones[2][3] = {
			{ TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l") },
			{ TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r") } };

		const FBoneContainer& BC = Output.Pose.GetBoneContainer();
		FCSPose<FCompactPose> CS;
		CS.InitPose(Output.Pose);
		TArray<FBoneTransform> NewTransforms;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			FCompactPoseBoneIndex Idx[3] = { FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE) };
			bool bValid = true;
			for (int32 b = 0; b < 3; ++b)
			{
				const int32 MeshIdx = BC.GetPoseBoneIndexForBoneName(Bones[Side][b]);
				Idx[b] = MeshIdx != INDEX_NONE ? BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx)) : FCompactPoseBoneIndex(INDEX_NONE);
				bValid &= Idx[b].IsValid();
			}
			if (!bValid)
			{
				continue;
			}

			const FTransform Up0 = CS.GetComponentSpaceTransform(Idx[0]);
			const FTransform Lo0 = CS.GetComponentSpaceTransform(Idx[1]);
			const FTransform Ha0 = CS.GetComponentSpaceTransform(Idx[2]);
			FTransform Up = Up0, Lo = Lo0, Ha = Ha0;
			// Degenerate input (pole on the arm line, NaN targets) makes the solver produce NaN: skip this arm
			const FVector Root = Up0.GetLocation();
			const FVector ToEff = WristTargetCS[Side] - Root;
			const FVector ToPole = ElbowTargetCS[Side] - Root;
			if (ToEff.ContainsNaN() || ToPole.ContainsNaN() || ToEff.SizeSquared() < 1.f
				|| FVector::CrossProduct(ToEff.GetSafeNormal(), ToPole.GetSafeNormal()).SizeSquared() < 1e-4f)
			{
				continue;
			}
			AnimationCore::SolveTwoBoneIK(Up, Lo, Ha, ElbowTargetCS[Side], WristTargetCS[Side], false, 1.f, 1.f);
			if (Up.ContainsNaN() || Lo.ContainsNaN() || Ha.ContainsNaN())
			{
				continue;
			}
			// Keep the animated wrist relative to the forearm
			Ha.SetRotation(Lo.GetRotation() * (Lo0.GetRotation().Inverse() * Ha0.GetRotation()));

			auto Mix = [this](const FTransform& A, const FTransform& B)
			{
				FTransform T = A;
				T.SetTranslation(FMath::Lerp(A.GetTranslation(), B.GetTranslation(), ArmIKAlpha));
				T.SetRotation(FQuat::Slerp(A.GetRotation(), B.GetRotation(), ArmIKAlpha).GetNormalized());
				return T;
			};
			NewTransforms.Add(FBoneTransform(Idx[0], Mix(Up0, Up)));
			NewTransforms.Add(FBoneTransform(Idx[1], Mix(Lo0, Lo)));
			NewTransforms.Add(FBoneTransform(Idx[2], Mix(Ha0, Ha)));
		}
		if (NewTransforms.Num() > 0)
		{
			NewTransforms.Sort(FCompareBoneTransformIndex());
			CS.SafeSetCSBoneTransforms(NewTransforms);
			FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(MoveTemp(CS), Output.Pose);
		}
	}

	// Last line of defence: a NaN / non-unit bone would poison bounds, physics and the ball
	static bool bLoggedBadPose = false;
	for (FCompactPoseBoneIndex B : Output.Pose.ForEachBoneIndex())
	{
		FTransform& T = Output.Pose[B];
		if (T.ContainsNaN())
		{
			T = Output.Pose.GetRefPose(B);
			if (!bLoggedBadPose)
			{
				bLoggedBadPose = true;
				UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] NaN bone in pose (index %d), reset to ref pose"), B.GetInt());
			}
		}
		else if (!T.IsRotationNormalized())
		{
			T.NormalizeRotation();
		}
	}
	return true;
}
