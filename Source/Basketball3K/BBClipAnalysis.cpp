#include "BBClipAnalysis.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "BBBall.h"

namespace BBClip
{
	const TCHAR* const PalmBoneNames[2][2] = { { TEXT("middle_01_l"), TEXT("hand_l") }, { TEXT("middle_01_r"), TEXT("hand_r") } };

	int32 FindPalmBone(const FReferenceSkeleton& Ref, int32 Hand)
	{
		for (const TCHAR* N : PalmBoneNames[Hand])
		{
			const int32 I = Ref.FindBoneIndex(FName(N));
			if (I != INDEX_NONE) return I;
		}
		return INDEX_NONE;
	}

	// Component-space bone position of a clip at time T (root XY locked like in the anim instance)
	FVector ClipBoneCS(const UAnimSequence* Seq, const FReferenceSkeleton& Ref, int32 Bone, float T)
	{
		FTransform Acc = FTransform::Identity;
		const FAnimExtractContext Ctx(double(T), false);
		for (int32 i = Bone; i != INDEX_NONE; i = Ref.GetParentIndex(i))
		{
			FTransform L;
			Seq->GetBoneTransform(L, FSkeletonPoseBoneIndex(i), Ctx, false);
			if (i == 0)
			{
				L.SetTranslation(FVector(0.f, 0.f, L.GetTranslation().Z));
			}
			Acc = Acc * L;
		}
		return Acc.GetLocation();
	}

	// Hand contacts in a dribble clip: each hand "top -> lowest point" stroke that ends low enough is a catch -> push
	TArray<FBBContact> FindContacts(const UAnimSequence* Seq)
	{
		TArray<FBBContact> Out;
		const USkeleton* Sk = Seq ? Seq->GetSkeleton() : nullptr;
		if (!Sk)
		{
			return Out;
		}
		const FReferenceSkeleton& Ref = Sk->GetReferenceSkeleton();
		const float Dt = 1.f / 60.f;
		const int32 N = FMath::Max(2, FMath::FloorToInt(Seq->GetPlayLength() / Dt));
		for (int32 Hand = 0; Hand < 2; ++Hand)
		{
			const int32 Bone = FindPalmBone(Ref, Hand);
			if (Bone == INDEX_NONE)
			{
				continue;
			}
			TArray<float> Z;
			Z.SetNum(N);
			for (int32 i = 0; i < N; ++i)
			{
				Z[i] = float(ClipBoneCS(Seq, Ref, Bone, i * Dt).Z);
			}
			// Extrema with hysteresis (ignores small wobbles)
			constexpr float Hys = 6.f;
			TArray<TPair<int32, bool>> Ext; // index, is max
			int32 Dir = 1, ExtI = 0;
			for (int32 i = 1; i < N; ++i)
			{
				if (Dir > 0)
				{
					if (Z[i] > Z[ExtI]) ExtI = i;
					else if (Z[ExtI] - Z[i] > Hys) { Ext.Add({ ExtI, true }); Dir = -1; ExtI = i; }
				}
				else
				{
					if (Z[i] < Z[ExtI]) ExtI = i;
					else if (Z[i] - Z[ExtI] > Hys) { Ext.Add({ ExtI, false }); Dir = 1; ExtI = i; }
				}
			}
			for (int32 k = 0; k + 1 < Ext.Num(); ++k)
			{
				if (Ext[k].Value && !Ext[k + 1].Value)
				{
					const float Top = Z[Ext[k].Key], Low = Z[Ext[k + 1].Key];
					if (Top - Low > 12.f && Low < 95.f)
					{
						FBBContact C;
						C.Start = Ext[k].Key * Dt;
						C.End = Ext[k + 1].Key * Dt;
						C.Hand = Hand;
						Out.Add(C);
					}
				}
			}
		}
		Out.Sort([](const FBBContact& A, const FBBContact& B) { return A.Start < B.Start; });
		return Out;
	}

	// Facing + pelvis offset correction so the clip faces the mannequin's forward (+Y) and stands at the origin
	FTransform ComputeClipFix(const UAnimSequence* Seq, float T0, float T1)
	{
		const FReferenceSkeleton& Ref = Seq->GetSkeleton()->GetReferenceSkeleton();
		const int32 CL = Ref.FindBoneIndex(TEXT("clavicle_l")), CR = Ref.FindBoneIndex(TEXT("clavicle_r"));
		const int32 Pelvis = Ref.FindBoneIndex(TEXT("pelvis"));
		if (CL == INDEX_NONE || CR == INDEX_NONE || Pelvis == INDEX_NONE)
		{
			return FTransform::Identity;
		}
		FVector Fwd = FVector::ZeroVector, Pel = FVector::ZeroVector;
		constexpr int32 N = 24;
		for (int32 i = 0; i < N; ++i)
		{
			const float T = FMath::Lerp(T0, T1, (i + 0.5f) / N);
			const FVector Right = ClipBoneCS(Seq, Ref, CR, T) - ClipBoneCS(Seq, Ref, CL, T);
			Fwd += FVector::CrossProduct(Right, FVector::UpVector).GetSafeNormal2D(); // mannequin: right = -X, forward = +Y
			Pel += ClipBoneCS(Seq, Ref, Pelvis, T);
		}
		Fwd = Fwd.GetSafeNormal2D();
		if (Fwd.IsNearlyZero())
		{
			return FTransform::Identity;
		}
		const float YawDeg = 90.f - FMath::RadiansToDegrees(FMath::Atan2(float(Fwd.Y), float(Fwd.X)));
		const FQuat Rot(FVector::UpVector, FMath::DegreesToRadians(YawDeg));
		const FVector PelRot = Rot.RotateVector(Pel / N);
		return FTransform(Rot, FVector(-PelRot.X, -PelRot.Y, 0.f));
	}

	// Release = shooting hand at its highest point (arm extended), a touch earlier
	float FindShotRelease(const UAnimSequence* Seq, int32 Hand, float* OutPeakZ)
	{
		const FReferenceSkeleton& Ref = Seq->GetSkeleton()->GetReferenceSkeleton();
		const int32 Bone = FindPalmBone(Ref, Hand);
		const float Len = Seq->GetPlayLength();
		float Best = Len * 0.5f, BestZ = -1e9f;
		for (float T = 0.f; T < Len * 0.85f; T += 1.f / 60.f)
		{
			const float Zt = Bone != INDEX_NONE ? float(ClipBoneCS(Seq, Ref, Bone, T).Z) : 0.f;
			if (Zt > BestZ) { BestZ = Zt; Best = T; }
		}
		if (OutPeakZ)
		{
			*OutPeakZ = BestZ;
		}
		return FMath::Max(Best - 0.03f, 0.05f);
	}

	float FindShotReleaseAnyHand(const UAnimSequence* Seq, int32& OutHand)
	{
		float PeakL = 0.f, PeakR = 0.f;
		const float TL = FindShotRelease(Seq, 0, &PeakL);
		const float TR = FindShotRelease(Seq, 1, &PeakR);
		OutHand = PeakL > PeakR + 2.f ? 0 : 1; // ties go to the right hand
		return OutHand == 0 ? TL : TR;
	}

	FVector RootTranslation(const UAnimSequence* Seq, float T)
	{
		FTransform L;
		Seq->GetBoneTransform(L, FSkeletonPoseBoneIndex(0), FAnimExtractContext(double(FMath::Clamp(T, 0.f, Seq->GetPlayLength())), false), false);
		return L.GetTranslation();
	}

	FVector ClipTravel(const UAnimSequence* Seq, float T0, float T1, const FTransform& Fix)
	{
		const FVector D = RootTranslation(Seq, T1) - RootTranslation(Seq, T0);
		const FVector R = Fix.GetRotation().RotateVector(D);
		return FVector(R.X, R.Y, 0.f);
	}

	// Ball between two hand contacts: down to the floor, bounce (restitution ~0.78), up into the next hand.
	FVector BounceBall(const FVector& P0, const FVector& P1, float S, float D, float FloorZ)
	{
		const float G = 980.f, E = 0.78f, R = BBBallDims::Radius;
		D = FMath::Max(D, 0.05f);
		S = FMath::Clamp(S, 0.f, D);
		const float H0 = FMath::Max(float(P0.Z) - FloorZ - R, 1.f);
		const float H1 = FMath::Max(float(P1.Z) - FloorZ - R, 1.f);
		auto Miss = [&](float Tb)
		{
			const float V0 = (H0 - 0.5f * G * Tb * Tb) / Tb;
			const float Tu = D - Tb;
			return E * (V0 + G * Tb) * Tu - 0.5f * G * Tu * Tu - H1;
		};
		float Lo = 0.02f * D, Hi = FMath::Min(0.98f * D, FMath::Sqrt(2.f * H0 / G)); // V0 >= 0
		float Tb = 0.4f * D;
		if (Hi > Lo)
		{
			float FLo = Miss(Lo), FHi = Miss(Hi);
			if (FLo * FHi <= 0.f)
			{
				for (int32 It = 0; It < 30; ++It)
				{
					const float Mid = 0.5f * (Lo + Hi);
					const float FM = Miss(Mid);
					if (FLo * FM <= 0.f) { Hi = Mid; FHi = FM; } else { Lo = Mid; FLo = FM; }
				}
				Tb = 0.5f * (Lo + Hi);
			}
			else
			{
				Tb = FMath::Abs(FLo) < FMath::Abs(FHi) ? Lo : Hi;
			}
		}
		float Z;
		if (S < Tb)
		{
			const float V0 = (H0 - 0.5f * G * Tb * Tb) / Tb;
			Z = H0 - V0 * S - 0.5f * G * S * S;
		}
		else
		{
			const float Tu = FMath::Max(D - Tb, 0.01f);
			const float Vu = (H1 + 0.5f * G * Tu * Tu) / Tu; // arrives exactly in the next hand
			const float U = S - Tb;
			Z = Vu * U - 0.5f * G * U * U;
		}
		const FVector XY = FMath::Lerp(P0, P1, S / D);
		return FVector(XY.X, XY.Y, FloorZ + R + FMath::Max(Z, 0.f));
	}
}
