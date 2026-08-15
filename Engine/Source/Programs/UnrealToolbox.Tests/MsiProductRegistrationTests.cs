// Copyright Epic Games, Inc. All Rights Reserved.

using Xunit;

namespace UnrealToolbox.Tests
{
	public class MsiProductRegistrationTests
	{
		const string ProductCodeD = "abcdefab-cdef-4abc-8def-abcdefabcdef";
		const string ProductCodeB = "{ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF}";
		const string CanonicalProductCodeB = "{ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF}";

		[Fact]
		public void InvalidProductCodeDoesNotCallNativeQuery()
		{
			bool nativeCalled = false;

			bool result = MsiProductRegistration.IsInstalled(
				"not-a-product-code",
				() => true,
				(string productCode) =>
				{
					nativeCalled = true;
					return MsiInstallState.Default;
				});

			Assert.False(result);
			Assert.False(nativeCalled);
		}

		[Fact]
		public void DefaultInstallStateReportsInstalled()
		{
			bool result = MsiProductRegistration.IsInstalled(
				ProductCodeD,
				() => true,
				(string productCode) => MsiInstallState.Default);

			Assert.True(result);
		}

		[Fact]
		public void NonDefaultInstallStateDoesNotReportInstalled()
		{
			bool result = MsiProductRegistration.IsInstalled(
				ProductCodeD,
				() => true,
				(string productCode) => MsiInstallState.Source);

			Assert.False(result);
		}

		[Fact]
		public void DProductCodeIsSentAsCanonicalBracedBProductCode()
		{
			string? queriedProductCode = null;

			bool result = MsiProductRegistration.IsInstalled(
				ProductCodeD,
				() => true,
				(string productCode) =>
				{
					queriedProductCode = productCode;
					return MsiInstallState.Default;
				});

			Assert.True(result);
			Assert.Equal(CanonicalProductCodeB, queriedProductCode);
		}

		[Fact]
		public void BProductCodeIsSentAsCanonicalBracedBProductCode()
		{
			string? queriedProductCode = null;

			bool result = MsiProductRegistration.IsInstalled(
				ProductCodeB,
				() => true,
				(string productCode) =>
				{
					queriedProductCode = productCode;
					return MsiInstallState.Default;
				});

			Assert.True(result);
			Assert.Equal(CanonicalProductCodeB, queriedProductCode);
		}

		[Fact]
		public void OffWindowsDoesNotCallNativeQuery()
		{
			bool nativeCalled = false;

			bool result = MsiProductRegistration.IsInstalled(
				ProductCodeD,
				() => false,
				(string productCode) =>
				{
					nativeCalled = true;
					return MsiInstallState.Default;
				});

			Assert.False(result);
			Assert.False(nativeCalled);
		}
	}
}
