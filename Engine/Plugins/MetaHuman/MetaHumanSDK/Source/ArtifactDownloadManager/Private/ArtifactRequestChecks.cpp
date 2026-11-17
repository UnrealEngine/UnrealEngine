// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactRequestChecks.h"

#include "Misc/AsciiSet.h"

#include "ArtifactDownloadManagerTypes.h"

namespace UE::ArtifactDownloadManager
{
bool IsValidAgreementId(const FStringView Id)
{
	// Characters a URL never needs to encode.
	constexpr FAsciiSet Allowed("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.~");

	// . and .. are path segments the HTTP stack may fold away.
	return !Id.IsEmpty() && Id.Len() <= MaxAgreementIdLength && Id != TEXT(".") && Id != TEXT("..") && FAsciiSet::HasOnly(Id, Allowed);
}

bool IsValidAgreement(const FArtifactAgreement& Agreement)
{
	return Agreement.Version >= 1 && IsValidAgreementId(Agreement.Id);
}
} // namespace UE::ArtifactDownloadManager
