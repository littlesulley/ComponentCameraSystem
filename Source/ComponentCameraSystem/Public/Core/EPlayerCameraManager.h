// Copyright 2023 by Sulley. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include <array>
#include "Camera/PlayerCameraManager.h"
#include "Curves/CurveFloat.h"
#include "Shakes/WaveOscillatorCameraShakePattern.h"
#include "Shakes/PerlinNoiseCameraShakePattern.h"
#include "Utils/ECameraTypes.h"
#include "Engine/Scene.h"
#include "Camera/CameraTypes.h"
#include "Camera/CameraShakeSourceComponent.h"
#include "UObject/ScriptInterface.h"
#include "EPlayerCameraManager.generated.h"

class IBlendableInterface;

template <size_t Order, typename ElementType>
class InertBlendingPolynomial
{
public:
	template <class... CoefficientTypes>
	InertBlendingPolynomial(CoefficientTypes&&... coefficients)
	{
		Coefficients = TStaticArray<ElementType, Order + 1>(InPlace, ElementType{});
		std::array<ElementType, Order + 1> ArrayCoeffiients{ std::forward<CoefficientTypes>(coefficients)... };
		for (size_t idx = 0; idx < Order + 1; ++idx)
		{
			Coefficients[idx] = ArrayCoeffiients[idx];
		}
	}

	ElementType Evaluate(float TimeStamp)
	{
		ElementType Result = ElementType{ 0.0f };
		for (auto index = 0; index < Order + 1; ++index)
		{
			Result = Result * TimeStamp + Coefficients[index];
		}
		return Result;
	}

private:
	TStaticArray<ElementType, Order + 1> Coefficients;
};

template <typename DataType, typename ConcreteInertializerType>
	requires requires (ConcreteInertializerType I) {
		{ I.Evaluate(0.0f, DataType{}) } -> std::convertible_to<DataType>;
		{ I.Evaluate(0.0f, DataType{}, 0.0f, 0.0f) } -> std::convertible_to<DataType>;
		ConcreteInertializerType{ FMinimalViewInfo{}, FMinimalViewInfo{}, FMinimalViewInfo{}, 0.f, 0.f };
}
struct CameraInitializer
{
	CameraInitializer()
		: ConcreteInertializer{}
	{
	}
	CameraInitializer(const FMinimalViewInfo& LastFrameView, const FMinimalViewInfo& CurrentFrameView, const FMinimalViewInfo& PendingFrameView, float BlendTime, float DeltaTime)
		: ConcreteInertializer(LastFrameView, CurrentFrameView, PendingFrameView, BlendTime, DeltaTime)
	{
	}

	DataType Evaluate(float TimeStamp, DataType TargetData)
	{
		return ConcreteInertializer.Evaluate(TimeStamp, TargetData);
	}

	DataType Evaluate(float TimeStamp, DataType TargetData, float BlendPct, UCurveFloat* Curve, float CurveWeight, float CurveShape)
	{
		auto [BlendCurveValue, BlendWeight] = GetBlendCurveValue(BlendPct, Curve, CurveWeight, CurveShape);
		return ConcreteInertializer.Evaluate(TimeStamp, TargetData, BlendCurveValue, BlendWeight);
	}

private:
	ConcreteInertializerType ConcreteInertializer;

	static std::pair<float, float> GetBlendCurveValue(float BlendPct, UCurveFloat* Curve, float CurveWeight, float CurveShape)
	{
		float CurveValue = Curve->GetFloatValue(BlendPct);
		float Weight;

		{
			if (BlendPct > 0.5f)
			{
				BlendPct = 1.0 - BlendPct;
			}
			BlendPct *= 2;
			float BlendPoly = FMath::Pow(BlendPct, 4) * (35 - 84 * BlendPct + 70 * FMath::Pow(BlendPct, 2) - 20 * FMath::Pow(BlendPct, 3));
			Weight = CurveWeight * FMath::Loge(1 + BlendPoly * CurveShape) / FMath::Loge(1.0 + CurveShape);
		}

		return { CurveValue, Weight };
	}
};

struct CameraPositionalInertializer
{
public:
	CameraPositionalInertializer() = default;
	CameraPositionalInertializer(const CameraPositionalInertializer&) = default;
	CameraPositionalInertializer(CameraPositionalInertializer&&) = default;
	CameraPositionalInertializer& operator=(const CameraPositionalInertializer&) = default;
	CameraPositionalInertializer& operator=(CameraPositionalInertializer&&) = default;

	CameraPositionalInertializer(const FMinimalViewInfo& LastFrameView, const FMinimalViewInfo& CurrentFrameView, const FMinimalViewInfo& PendingFrameView, float BlendTime, float DeltaTime)
	{
		FVector LastFrameLocation = LastFrameView.Location;
		FVector CurrentFrameLocation = CurrentFrameView.Location;
		FVector PendingLocation = PendingFrameView.Location;

		FVector InitialDirection = CurrentFrameLocation - PendingLocation;
		float InitialLength = InitialDirection.Length();
		InitialDirection.Normalize();

		FVector PreviousDirection = LastFrameLocation - PendingLocation;
		float PreviousLength = PreviousDirection.Dot(InitialDirection);
		float InitialVelocity = (InitialLength - PreviousLength) / DeltaTime;

		_InitialLength = InitialLength;
		_InitialDirection = InitialDirection;

		float PositionInitialAcceleration = (-8.0 * InitialVelocity * BlendTime - 20.0 * InitialLength) / (BlendTime * BlendTime);
		float PositionA = -(PositionInitialAcceleration * BlendTime * BlendTime + 6.0 * InitialVelocity * BlendTime + 12.0 * InitialLength) / (2.0 * FMath::Pow(BlendTime, 5.0));
		float PositionB = (3.0 * PositionInitialAcceleration * BlendTime * BlendTime + 16.0 * InitialVelocity * BlendTime + 30.0 * InitialLength) / (2.0 * FMath::Pow(BlendTime, 4.0));
		float PositionC = -(3.0 * PositionInitialAcceleration * BlendTime * BlendTime + 12.0 * InitialVelocity * BlendTime + 20.0 * InitialLength) / (2.0 * FMath::Pow(BlendTime, 3.0));
		float PositionD = PositionInitialAcceleration / 2.0;
		float PositionE = InitialVelocity;
		float PositionF = InitialLength;
		Poly = InertBlendingPolynomial<5, float>{ PositionA, PositionB, PositionC, PositionD, PositionE, PositionF };
	}

	FVector Evaluate(float BlendDuration, FVector TargetLocation)
	{
		float NewLength = Poly.Evaluate(BlendDuration);
		return NewLength * _InitialDirection + TargetLocation;
	}

	FVector Evaluate(float BlendDuration, FVector TargetLocation, float BlendCurveValue, float BlendWeight)
	{
		float NewLength = Poly.Evaluate(BlendDuration);
		NewLength = (1.f - BlendWeight) * NewLength + BlendWeight * (BlendCurveValue * _InitialLength);
		return NewLength * _InitialDirection + TargetLocation;
	}

private:
	float _InitialLength;
	FVector _InitialDirection;
	InertBlendingPolynomial<5, float> Poly;
};

struct CameraRotationalInertializer
{
public:
	CameraRotationalInertializer() = default;
	CameraRotationalInertializer(const CameraRotationalInertializer&) = default;
	CameraRotationalInertializer(CameraRotationalInertializer&&) = default;
	CameraRotationalInertializer& operator=(const CameraRotationalInertializer&) = default;
	CameraRotationalInertializer& operator=(CameraRotationalInertializer&&) = default;

	CameraRotationalInertializer(const FMinimalViewInfo& LastFrameView, const FMinimalViewInfo& CurrentFrameView, const FMinimalViewInfo& PendingFrameView, float BlendTime, float DeltaTime)
	{
		FRotator LastFrameRotation = LastFrameView.Rotation;
		FRotator CurrentFrameRotation = CurrentFrameView.Rotation;
		FRotator PendingRotation = PendingFrameView.Rotation;

		FVector VectorCurrentFrameRotation = FVector(CurrentFrameRotation.Yaw, CurrentFrameRotation.Pitch, CurrentFrameRotation.Roll);
		FVector VectorLastFrameRotation = FVector(LastFrameRotation.Yaw, LastFrameRotation.Pitch, LastFrameRotation.Roll);
		FVector VectorTargetRotation = FVector(PendingRotation.Yaw, PendingRotation.Pitch, PendingRotation.Roll);
		FVector InitialDirection = VectorCurrentFrameRotation - VectorTargetRotation;
		FVector InitialVelocity = VectorCurrentFrameRotation - VectorLastFrameRotation;

		float NormalizedYaw = NormalizeYaw(InitialDirection.X);
		float NormalizedPitch = NormalizePitch(InitialDirection.Y);
		InitialDirection = FVector(NormalizedYaw, NormalizedPitch, InitialDirection.Z);

		NormalizedYaw = NormalizeYaw(InitialVelocity.X);
		NormalizedPitch = NormalizePitch(InitialVelocity.Y);
		InitialVelocity = FVector(NormalizedYaw, NormalizedPitch, InitialVelocity.Z);
		InitialVelocity = InitialVelocity / DeltaTime;

		_InitialDirection = InitialDirection;

		FVector RotInitialAcceleration = (-8.0 * InitialVelocity * BlendTime - 20.0 * InitialDirection) / (BlendTime * BlendTime);
		FVector RotA = -(RotInitialAcceleration * BlendTime * BlendTime + 6.0 * InitialVelocity * BlendTime + 12.0 * InitialDirection) / (2.0 * FMath::Pow(BlendTime, 5.0));
		FVector RotB = (3.0 * RotInitialAcceleration * BlendTime * BlendTime + 16.0 * InitialVelocity * BlendTime + 30.0 * InitialDirection) / (2.0 * FMath::Pow(BlendTime, 4.0));
		FVector RotC = -(3.0 * RotInitialAcceleration * BlendTime * BlendTime + 12.0 * InitialVelocity * BlendTime + 20.0 * InitialDirection) / (2.0 * FMath::Pow(BlendTime, 3.0));
		FVector RotD = RotInitialAcceleration / 2.0;
		FVector RotE = InitialVelocity;
		FVector RotF = InitialDirection;
		Poly = InertBlendingPolynomial<5, FVector>{ RotA, RotB, RotC, RotD, RotE, RotF };
	}

	FRotator Evaluate(float BlendDuration, FRotator TargetRotation)
	{
		FVector NewRot = Poly.Evaluate(BlendDuration) + FVector(TargetRotation.Yaw, TargetRotation.Pitch, TargetRotation.Roll);
		return FRotator(NewRot.Y, NewRot.X, NewRot.Z);
	}

	FRotator Evaluate(float BlendDuration, FRotator TargetRotation, float BlendCurveValue, float BlendWeight)
	{
		FVector NewRot = Poly.Evaluate(BlendDuration);
		NewRot = (1.f - BlendWeight) * NewRot + BlendWeight * (BlendCurveValue * _InitialDirection);
		NewRot += FVector(TargetRotation.Yaw, TargetRotation.Pitch, TargetRotation.Roll);
		return FRotator(NewRot.Y, NewRot.X, NewRot.Z);
	}

private:
	FVector _InitialDirection;
	InertBlendingPolynomial<5, FVector> Poly;

	float NormalizeYaw(float Angle)
	{
		if (Angle > 180)
		{
			return Angle - 360;
		}
		if (Angle < -180)
		{
			return Angle + 360;
		}
		return Angle;
	};
	float NormalizePitch(float Angle)
	{
		if (Angle > 90)
		{
			return Angle - 180;
		}
		if (Angle < -90)
		{
			return Angle + 180;
		}
		return Angle;
	};
};

/**
 * This is the customized player camera manager. The main goal is to enable adding and clearing camera post processing effects,
 * such as depth of field, bloom, exposure, color grading, etc. Later uses, if necessary, will further extend this class.
 */
UCLASS(classGroup = "ECamera")
class COMPONENTCAMERASYSTEM_API AEPlayerCameraManager : public APlayerCameraManager
{
	GENERATED_BODY()

public:
	AEPlayerCameraManager(const FObjectInitializer& ObjectInitializer);

protected:
//  <- Post process and blendables. -> //

	FPostProcessSettings PostProcessMaterialSettings;
	TArray<FWeightedPostProcess> WeightedPostProcesses;
	TArray<FWeightedBlendableObject> WeightedBlendables;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EPlayerCameraManager|PostProcess")
	float MaterialWeight = 1.0f;

//  <- Post process and blendables. -> //

//  <- Screen fade. -> //

	bool bEFading = false;
	FVector2D EFadeAlpha;
	float EFadeInTime;
	float EFadeOutTime;
	float EFadeDuration;
	float EFadeTimeRemaining;
	TEnumAsByte<EEasingFunc::Type> EFadeInFunc;
	TEnumAsByte<EEasingFunc::Type> EFadeOutFunc;

//  <- Screen fade. -> //

//  <- Actor dither fade. -> //

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EPlayerCameraManager|Dither")
	bool bEnableDither;

	/** A set of params defining object fade. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EPlayerCameraManager|Dither", meta = (EditCondition = "bEnableDither == true"))
	FDitherParams DitherFadeParams;

	/** Maximum dither fade weight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EPlayerCameraManager|Dither", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bEnableDither == true"))
	float MaxWeight;

	/** Fade in time. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EPlayerCameraManager|Dither", meta = (ClampMin = "0.0", ClampMax = "5.0", EditCondition = "bEnableDither == true"))
	float DitherFadeInTime;

	/** Fade out time. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EPlayerCameraManager|Dither", meta = (ClampMin = "0.0", ClampMax = "5.0", EditCondition = "bEnableDither == true"))
	float DitherFadeOutTime;

	/** Tick interval, in seconds. Large values save more performance but will result in lagging. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EPlayerCameraManager|Dither", meta = (EditCondition = "bEnableDither == true"))
	float DitherTickInterval;

	TMap<const AActor*, FFadedObjectInfo> DitherFadeActors;
	TMap<const APawn*, FFadedObjectInfo> DitherFadeSelf;
	float ElapsedIntervalTime;

//  <- Actor dither fade. -> //

//  <- Photo mode camera. -> //
	
	/** Photo mode camera class. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "EPlayerCameraManager|PhotoMode")
	TSubclassOf<class AEPhotoCamera> PhotoModeCamera;

	/** Photo mode UI. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "EPlayerCameraManager|PhotoMode")
	TSubclassOf<class UUserWidget> PhotoModeWidget;
	
	/** Actor types that are not paused in photo mode. Currently not working for Niagara particles. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "EPlayerCameraManager|PhotoMode")
	TArray<TSubclassOf<AActor>> UnpausableObjects;

	TObjectPtr<UUserWidget> PhotoModeUI = nullptr;
	TObjectPtr<APawn> ControlledPawn = nullptr;
	FVector PivotPosition;

	bool bOriginalEnableDither = true;

//  <- Photo mode camera. -> //

//  <- Inertialization blending. -> //
	
public:
	bool bUseInertBlending = false;
	bool bCreatedInertFunction = false;
	bool bAutoBlendTime = false;
	float MaxPositionAcceleration;
	UCurveFloat* TargetBlendCurve;
	float TargetBlendCurveWeight;
	float TargetBlendCurveShape;

	CameraInitializer<FRotator, CameraRotationalInertializer> RotationalInertializer;
	CameraInitializer<FVector, CameraPositionalInertializer> PositionalInertializer;

//  <- Inertialization blending. -> //

public:
	virtual void ApplyCameraModifiers(float DeltaTime, FMinimalViewInfo& InOutPOV) override;

protected:
	virtual void DoUpdateCamera(float DeltaTime) override;
	virtual void DoEasyUpdateCamera(float DeltaTime);
	virtual void DoDitherFade(float DeltaTime);

public:
	/** Applies a post process material to the player camera manager. The InWeight here is different from that in AddPostProcess. This one may not perform as you expected.
	 *  @param InBlendableObject - The post process material to add.
	 *  @param InWeight - Amount of influence the post process effect will have. 1 means full effect, while 0 means no effect.
	 * 	@param InBlendInTime - Time used to blend into this post process.
	 *	@param InDuration - Duration for this post process. Set as 0 to keep it infinite.
	 *  @param InBlendOutTime - Time used to blend out of this post process.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|PostProcess")
	void AddBlendable(const TScriptInterface<IBlendableInterface>& InBlendableObject, const float InWeight = 1.f, const float InBlendInTime = 0.5f, const float InDuration = 0.0f, const float InBlendOutTime = 0.5f);

	/** Removes a post process material added to the player camera manager.
	 *  @param InBlendableObject - The post process material to remove.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|PostProcess")
	void RemoveBlendable(const TScriptInterface<IBlendableInterface>& InBlendableObject);

	/** Removes all completed blendables. */
	UFUNCTION(BlueprintCallable, Category = "ECamera|PostProcess")
	void RemoveCompletedBlendables();

	/** Add a post process to the player camera manager.
	 *  @param InPostProcess - The post process setting to add.
	 *  @param InWeight - Amount of influence the post process effect will have. 1 means full effect, while 0 means no effect.
	 *  @param InBlendInTime - Time used to blend into this post process.
	 *	@param InDuration - Duration for this post process. Set as 0 to keep it infinite.
	 *  @param InBlendOutTime - Time used to blend out of this post process.
  	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|PostProcess")
	void AddPostProcess(const FPostProcessSettings& InPostProcess, const float InWeight = 1.f, const float InBlendInTime = 0.5f, const float InDuration = 0.0f, const float InBlendOutTime = 0.5f);

	/** Removes all completed post processes. */
	UFUNCTION(BlueprintCallable, Category = "ECamera|PostProcess")
	void RemoveCompletedPostProcesses();

	/** Clears all post processes. */
	UFUNCTION(BlueprintCallable, Category = "ECamera|PostProcess")
	void RemoveAllPostProcesses();

	/**
	 * Does a camera fade to a solid color and then fades back.  Animates automatically.
	 * @param FromAlpha - Alpha at which to begin the fade. Range [0..1], where 0 is fully transparent and 1 is fully opaque solid color.
	 * @param ToAlpha - Alpha at which to finish in-fade.
	 * @param FadeInTime - How long the in-fade should take, in seconds.
	 * @param FadeInFunc - Blend function for in-fade.
	 * @param Duration - How long ToAlpha remains after finishing in-fase, in seconds.
	 * @param FadeOutTime - How long the out-fade should take, in seconds.
	 * @param FadeOutFunc - Blend function for out-fade.
	 * @param Color - Color to fade to/from.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|CameraFade", meta = (AdvancedDisplay = 2))
	virtual void EasyStartCameraFade(float FromAlpha, float ToAlpha, float FadeInTime, TEnumAsByte<EEasingFunc::Type> FadeInFunc, float Duration, float FadeOutTime, TEnumAsByte<EEasingFunc::Type> FadeOutFunc, FLinearColor Color);

	/**
	 * Stops camera fading.
	 * @param StopAlpha - Alpha at which fade stops.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|CameraFade")
	virtual void EasyStopCameraFade(float StopAlpha = 0.0f);

	/**
	 * Immediately clear dither fading.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|Dither")
	virtual void ImmediatelyClearDither();

	/** Start camera shake using Wave Oscillator pattern. 
	 * @param Scale - Scalar defining how intense to play the shake. 1.0 is normal.
	 * @param PlaySpace - Which coordinate system to play the shake in (affects oscillations and camera anims).
	 * @param UserPlaySpaceRot - Coordinate system to play shake when PlaySpace == UserDefined.
	 * @param bSingleInstance - If true, only allow a single instance of this shake class to play at each time. Subsequent attempts to play this shake will simply restart the timer.
	 * @param CameraShakeSourceComponent - The CameraShakeSourceComponent to activate.
	 * @param LocationAmplitudeMultiplier - Amplitude multiplier for all location shake.
	 * @param LocationFrequencyMultiplier - Frequency multiplier for all location shake.
	 * @param X - Shake in the X axis.
	 * @param Y - Shake in the Y axis.
	 * @param Z - Shake in the Z axis.
	 * @param RotationAmplitudeMultiplier - Amplitude multiplier for all rotation shake.
	 * @param RotationFrequencyMultiplier - Frequency multiplier for all rotation shake.
	 * @param Pitch - Pitch shake.
	 * @param Yaw - Yaw shake.
	 * @param Roll - Roll shake.
	 * @param FOV - FOV shake.
	 * @param Duration - Duration in seconds of this shake. Zero or less means infinity.
	 * @param BlendInTime - Blend-in time for this shake. Zero or less means no blend-in.
	 * @param BlendOutTime - Blend-out time for this shake. Zero or less means no blend-out.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|CameraShake", meta = (DisplayName = "StartCameraShake(Wave)", AdvancedDisplay = 3))
	virtual UCameraShakeBase* StartCameraShakeWave(float Scale, 
												   ECameraShakePlaySpace PlaySpace, 
												   FRotator UserPlaySpaceRot, 
												   bool bSingleInstance = false,
												   UCameraShakeSourceComponent* CameraShakeSourceComponent = nullptr,
												   float LocationAmplitudeMultiplier = 1.f, 
												   float LocationFrequencyMultiplier = 1.f, 
												   FWaveOscillator X = FWaveOscillator(), 
												   FWaveOscillator Y = FWaveOscillator(), 
												   FWaveOscillator Z = FWaveOscillator(),
												   float RotationAmplitudeMultiplier = 1.f, 
												   float RotationFrequencyMultiplier = 1.f, 
												   FWaveOscillator Pitch = FWaveOscillator(), 
												   FWaveOscillator Yaw = FWaveOscillator(), 
												   FWaveOscillator Roll = FWaveOscillator(), 
												   FWaveOscillator FOV = FWaveOscillator(),
												   float Duration = 1.f, 
												   float BlendInTime = 0.2f, 
												   float BlendOutTime = 0.2f);

	/** Start camera shake using Perlin Noise pattern. 
	 * @param Scale - Scalar defining how intense to play the shake. 1.0 is normal.
	 * @param PlaySpace - Which coordinate system to play the shake in (affects oscillations and camera anims).
	 * @param UserPlaySpaceRot - Coordinate system to play shake when PlaySpace == UserDefined.
	 * @param bSingleInstance - If true, only allow a single instance of this shake class to play at each time. Subsequent attempts to play this shake will simply restart the timer.
	 * @param CameraShakeSourceComponent - The optional CameraShakeSourceComponent to activate.
	 * @param LocationAmplitudeMultiplier - Amplitude multiplier for all location shake.
	 * @param LocationFrequencyMultiplier - Frequency multiplier for all location shake.
	 * @param X - Shake in the X axis.
	 * @param Y - Shake in the Y axis.
	 * @param Z - Shake in the Z axis.
	 * @param RotationAmplitudeMultiplier - Amplitude multiplier for all rotation shake.
	 * @param RotationFrequencyMultiplier - Frequency multiplier for all rotation shake.
	 * @param Pitch - Pitch shake.
	 * @param Yaw - Yaw shake.
	 * @param Roll - Roll shake.
	 * @param FOV - FOV shake.
	 * @param Duration - Duration in seconds of this shake. Zero or less means infinity.
	 * @param BlendInTime - Blend-in time for this shake. Zero or less means no blend-in.
	 * @param BlendOutTime - Blend-out time for this shake. Zero or less means no blend-out.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|CameraShake", meta = (DisplayName = "StartCameraShake(Perlin)", AdvancedDisplay = 3))
	virtual UCameraShakeBase* StartCameraShakePerlin(float Scale,
												 	 ECameraShakePlaySpace PlaySpace,
													 FRotator UserPlaySpaceRot,
													 bool bSingleInstance = false,
													 UCameraShakeSourceComponent* CameraShakeSourceComponent = nullptr,
													 float LocationAmplitudeMultiplier = 1.f,
													 float LocationFrequencyMultiplier = 1.f,
													 FPerlinNoiseShaker X = FPerlinNoiseShaker(),
													 FPerlinNoiseShaker Y = FPerlinNoiseShaker(),
													 FPerlinNoiseShaker Z = FPerlinNoiseShaker(),
													 float RotationAmplitudeMultiplier = 1.f,
													 float RotationFrequencyMultiplier = 1.f,
													 FPerlinNoiseShaker Pitch = FPerlinNoiseShaker(),
													 FPerlinNoiseShaker Yaw = FPerlinNoiseShaker(),
													 FPerlinNoiseShaker Roll = FPerlinNoiseShaker(),
													 FPerlinNoiseShaker FOV = FPerlinNoiseShaker(),
													 float Duration = 1.f,
													 float BlendInTime = 0.2f,
													 float BlendOutTime = 0.2f);

	/** Start camera shake with shake class and optional packed oscillation parameters.
	 * @param ShakeClass - The class of camera shake to play.
	 * @param ShakeParams - Packed oscillation parameters. If ShakeClass is not specified, this parameter will be used.
	 * @param Scale - Scalar defining how intense to play the shake. 1.0 is normal.
	 * @param PlaySpace - Which coordinate system to play the shake in (affects oscillations and camera anims).
	 * @param UserPlaySpaceRot - Coordinate system to play shake when PlaySpace == UserDefined.
	 * @param bSingleInstance - If true, only allow a single instance of this shake class to play at each time. Subsequent attempts to play this shake will simply restart the timer.
	 * @param CameraShakeSourceComponent - The optional CameraShakeSourceComponent to activate.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|CameraShake", meta = (DisplayName = "EasyStartCameraShake", AdvancedDisplay = 3))
	virtual UCameraShakeBase* EasyStartCameraShake(TSubclassOf<UCameraShakeBase> ShakeClass, 
												   FPackedOscillationParams ShakeParams = FPackedOscillationParams(), 
												   float Scale = 1.0, 
												   ECameraShakePlaySpace PlaySpace = ECameraShakePlaySpace::CameraLocal, 
												   FRotator UserPlaySpaceRot = FRotator(0, 0, 0), 
												   bool bSingleInstance = false,
												   UCameraShakeSourceComponent * CameraShakeSourceComponent = nullptr);

	/** Start camera shake with shake class and optional packed oscillation parameters. This function is intended for temoprary camera shake, 
	 * i.e., camera shakes with finite duration. If you are using infinite camera shakes, though you can still specify an inifite time
	 * in this node, it's highly recommended to use UE's built-in `Start Camera Shake From Source` nodes and `Stop Camera Shake` to 
	 * terminate specific camera shake instances.
	 * @param ShakeClass - The class of camera shake to play.
	 * @param ShakeParams - Packed oscillation parameters. If ShakeClass is not specified, this parameter will be used.
	 * @param SpawnActor - Actor to which the camera shake source actor will be spawned and attached.
	 * @param SpawnLocation - Used when SpawnActor is null. Location where the camera shake source actor will be spawned.
	 * @param Attenuation - The attenuation profile for how camera shakes' intensity falls off with distance.
	 * @param InnerAttenuationRadius - Under this distance from the source, the camera shakes are at full intensity.
	 * @param OuterAttenuationRadius - Outside of this distance from the source, the cmaera shakes don't apply at all.
	 * @param Scale - Scalar defining how intense to play the shake. 1.0 is normal.
	 * @param PlaySpace - Which coordinate system to play the shake in (affects oscillations and camera anims).
	 * @param UserPlaySpaceRot - Coordinate system to play shake when PlaySpace == UserDefined.
	 * @param bSingleInstance - If true, only allow a single instance of this shake class to play at each time. Subsequent attempts to play this shake will simply restart the timer.
	 */
	UFUNCTION(BlueprintCallable, Category = "ECamera|CameraShake", meta = (DisplayName = "EasyStartCameraShakeFromSource", AdvancedDisplay = 4))
	virtual UCameraShakeBase* EasyStartCameraShakeFromSource(TSubclassOf<UCameraShakeBase> ShakeClass,
															 FPackedOscillationParams ShakeParams = FPackedOscillationParams(),
															 AActor* SpawnActor = nullptr,
															 FVector SpawnLocation = FVector::ZeroVector,
															 ECameraShakeAttenuation Attenuation = ECameraShakeAttenuation::Linear,
															 float InnerAttenuationRadius = 0.0f,
															 float OuterAttenuationRadius = 1000.0f,
															 float Scale = 1.0,
															 ECameraShakePlaySpace PlaySpace = ECameraShakePlaySpace::CameraLocal,
															 FRotator UserPlaySpaceRot = FRotator(0, 0, 0),
															 bool bSingleInstance = false);


	UFUNCTION(BlueprintCallable, Category = "ECamera|PhotoMode")
	void SwitchPhotoMode();

private:
	float GetBlendedWeight(const float& StartWeight, const float& TargetWeight, const float& BlendTime, const float& ElapsedTime);
	float GetPPWeight(float& Weight, float& BlendInTime, float& Duration, float& BlendOutTime, float& ElapsedBlendInTime, float& ElapsedDurationTime, float& ElapsedBlendOutTime, bool& bHasCompleted, const float& DeltaTime);
	
	TArray<FHitResult> DoDitherCollisionCheck(AActor* Target, float MaxLength, TArray<TEnumAsByte<EObjectTypeQuery>> ObjectTypes);
	void UpdateDitherWithFadeOut(float DeltaTime);
	void UpdateDitherWithDefault(float DeltaTime);
	void UpdateDitherWithNew(float DeltaTime, TArray<FHitResult>& OutHits);
	void UpdateSelfDitherWithDefault(float DeltaTime);
	void UpdateSelfDitherWithNew(float DeltaTime, TArray<FHitResult>& OutHits);
	void UpdateDitherWeightSingle(const AActor* Actor, FFadedObjectInfo& FadeInfo);
	void UpdateDitherWeight(TMap<const AActor*, FFadedObjectInfo> FadeActors);
	void UpdateDitherWeight(TMap<const APawn*, FFadedObjectInfo> FadeSelf);
	void OverrideDitherMaterials(const AActor* Actor);
	void OverrideDitherMaterials(const APawn* Pawn);
	void RestoreDitherMaterials(TArray<const AActor*> Actors);
	void RestoreDitherMaterials(TArray<const APawn*> Pawns);

public:
	UUserWidget* GetPhotoModeUI() { return PhotoModeUI; }
	FVector GetPhotoModePivotPosition() { return PivotPosition; }
	APawn* GetPhotoModeControlledPawn() { return ControlledPawn; }
	void PauseGame(class AEPhotoCamera* PhotoCamera);
	void UnpauseGame();
};
