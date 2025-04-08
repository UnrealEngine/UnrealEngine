// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"

#include "Containers/ArrayView.h"
#include "DetailsViewArgs.h"
#include "HAL/Platform.h"
#include "IStructureDetailsView.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Misc/Optional.h"
#include "PropertyEditorModule.h"
#include "Templates/SharedPointerFwd.h"
#include "Templates/Tuple.h"

#include "MediaViewerUtils.generated.h"

class FNotifyHook;
class FStructOnScope;
class FText;
class IStructureDetailsView;
class UMaterialInterface;
class UTextureRenderTarget2D;
enum EPixelFormat : uint8;
struct FDetailsViewArgs;
struct FStructureDetailsViewArgs;
template <typename T, typename... Ts> class TVariant;

UCLASS()
class UMediaViewerUserData : public UAssetUserData
{
	GENERATED_BODY()
};

namespace UE::MediaViewer::Private
{

class FMediaViewerUtils
{
public:
	static constexpr const TCHAR* TextureRenderMaterial_TextureParameterName = TEXT("Texture");

	static UMaterialInterface* GetTextureRenderMaterial();

	static TOptional<TVariant<FColor, FLinearColor>> GetPixelColor(TArrayView64<uint8> InPixelData, EPixelFormat InPixelFormat, 
		const FIntPoint& InTextureSize, const FIntPoint& InPixelCoords, int32 InMipLevel);

	static UTextureRenderTarget2D* RenderMaterial(TNotNull<UMaterialInterface*> InMaterial);

	static void RenderMaterial(TNotNull<UMaterialInterface*> InMaterial, TNotNull<UTextureRenderTarget2D*> InRenderTarget);

	static TSharedRef<IStructureDetailsView> CreateStructDetailsView(TSharedRef<FStructOnScope> InStructOnScope, const FText& InCustomName,
		FNotifyHook* InNotifyHook = nullptr);
};

} // UE::MediaViewer::Private
