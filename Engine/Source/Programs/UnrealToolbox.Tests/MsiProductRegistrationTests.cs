// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class MsiProductRegistrationTests
	{
		const string ProductCodeD = "abcdefab-cdef-4abc-8def-abcdefabcdef";
		const string ProductCodeB = "{ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF}";
		const string CanonicalProductCodeB = "{ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF}";
		const uint ErrorSuccess = 0;
		const uint ErrorMoreData = 234;
		const uint ErrorNoMoreItems = 259;
		const string RelatedProductCodeD = "01234567-89ab-4cde-8fab-0123456789ab";
		const string RelatedProductCodeB = "{01234567-89AB-4CDE-8FAB-0123456789AB}";
		const string SecondRelatedProductCodeB = "{11111111-2222-4333-8444-555555555555}";

		static MsiProductResolution ResolveWithRows(MsiInstallContext? context, string? userSid, IReadOnlyList<MsiProductInstance> rows, int productState = 5, bool useRelatedProduct = false)
		{
			return MsiProductRegistration.Resolve(
				ProductCodeD,
				useRelatedProduct ? RelatedProductCodeD : null,
				context,
				userSid,
				() => true,
				(string upgradeCode, uint reserved, uint productIndex, StringBuilder productCode) =>
				{
					Assert.Equal($"{{{RelatedProductCodeD.ToUpperInvariant()}}}", upgradeCode);
					if (productIndex == 0)
					{
						productCode.Append(RelatedProductCodeB);
						return ErrorSuccess;
					}
					return ErrorNoMoreItems;
				},
				(string? productCode, string? nativeUserSid, MsiInstallContext nativeContext, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					if (useRelatedProduct && productCode == CanonicalProductCodeB)
					{
						installedContext = nativeContext;
						return ErrorNoMoreItems;
					}
					Assert.Equal(useRelatedProduct ? RelatedProductCodeB : CanonicalProductCodeB, productCode);
					if (productIndex >= rows.Count)
					{
						installedContext = nativeContext;
						return ErrorNoMoreItems;
					}
					MsiProductInstance row = rows[(int)productIndex];
					installedProductCode.Append($"{{{row.ProductCode}}}");
					installedContext = row.Context;
					if (!String.IsNullOrEmpty(row.UserSid) && installedUserSid != null)
					{
						if (installedUserSidLength <= row.UserSid.Length)
						{
							installedUserSidLength = (uint)row.UserSid.Length;
							return ErrorMoreData;
						}
						installedUserSid.Append(row.UserSid);
						installedUserSidLength = (uint)row.UserSid.Length;
					}
					return ErrorSuccess;
				},
				(string productCode, string? nativeUserSid, MsiInstallContext nativeContext, string property, StringBuilder value, ref uint valueLength) =>
				{
					Assert.Equal("State", property);
					string state = productState.ToString(System.Globalization.CultureInfo.InvariantCulture);
					if (valueLength == 0)
					{
						valueLength = (uint)state.Length;
						return ErrorMoreData;
					}
					value.Append(state);
					valueLength = (uint)state.Length;
					return ErrorSuccess;
				},
				() => userSid ?? "S-1-5-21-current");
		}

		static uint UnexpectedProductProperty(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength)
		{
			throw new InvalidOperationException("There are no instances to query.");
		}

		[Fact]
		public void ExactPersistedInstanceRequiresInstallStateDefault()
		{
			List<string> calls = new List<string>();

			MsiProductResolution resolution = MsiProductRegistration.Resolve(
				ProductCodeD,
				null,
				MsiInstallContext.Machine,
				null,
				() => true,
				(string upgradeCode, uint reserved, uint productIndex, StringBuilder productCode) => throw new InvalidOperationException("Related products should not be queried for an exact persisted instance."),
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					calls.Add($"enum:{productIndex}");
					Assert.Equal(CanonicalProductCodeB, productCode);
					Assert.Null(userSid);
					Assert.Equal(MsiInstallContext.Machine, context);
					Assert.Equal(39, installedProductCode.Capacity);
					installedContext = MsiInstallContext.Machine;
					installedUserSidLength = 0;
					if (productIndex == 0)
					{
						installedProductCode.Append(CanonicalProductCodeB);
						return ErrorSuccess;
					}
					return ErrorNoMoreItems;
				},
				(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength) =>
				{
					calls.Add($"property:{property}:{valueLength}");
					Assert.Equal(CanonicalProductCodeB, productCode);
					Assert.Null(userSid);
					Assert.Equal(MsiInstallContext.Machine, context);
					Assert.Equal("State", property);
					if (valueLength == 0)
					{
						valueLength = 1;
						return ErrorMoreData;
					}
					value.Append("5");
					valueLength = 1;
					return ErrorSuccess;
				},
				() => "S-1-5-21-test");

			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ProductCodeD.ToUpperInvariant(), MsiInstallContext.Machine, null)), resolution);
			Assert.Equal(new[] { "enum:0", "property:State:0", "property:State:2", "enum:1" }, calls);
		}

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

		[Theory]
		[InlineData((int)MsiInstallState.Source)]
		[InlineData((int)MsiInstallState.Absent)]
		public void SourceOnlyAbsentAndWrongContextInstancesAreExcluded(int state)
		{
			MsiProductInstance machineInstance = new MsiProductInstance(ProductCodeD.ToUpperInvariant(), MsiInstallContext.Machine, null);
			MsiProductResolution resolution = ResolveWithRows(MsiInstallContext.Machine, null, new[] { machineInstance }, state);

			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null), resolution);

			MsiProductInstance wrongContextInstance = new MsiProductInstance(ProductCodeD.ToUpperInvariant(), MsiInstallContext.UserManaged, "S-1-5-21-current");
			resolution = ResolveWithRows(MsiInstallContext.Machine, null, new[] { wrongContextInstance });
			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null), resolution);
		}

		[Fact]
		public void AdvertisedOnlyInstanceReturnsAdvertised()
		{
			MsiProductInstance machineInstance = new MsiProductInstance(ProductCodeD.ToUpperInvariant(), MsiInstallContext.Machine, null);

			MsiProductResolution resolution = ResolveWithRows(MsiInstallContext.Machine, null, new[] { machineInstance }, (int)MsiInstallState.Advertised);

			Assert.Equal(MsiProductResolutionStatus.Advertised, resolution.Status);
			Assert.Null(resolution.Instance);
		}

		[Fact]
		public void AdvertisedOnlyRelatedProductReturnsAdvertised()
		{
			MsiProductInstance relatedInstance = new MsiProductInstance(RelatedProductCodeD.ToUpperInvariant(), MsiInstallContext.Machine, null);

			MsiProductResolution resolution = ResolveWithRows(MsiInstallContext.Machine, null, new[] { relatedInstance }, (int)MsiInstallState.Advertised, useRelatedProduct: true);

			Assert.Equal(MsiProductResolutionStatus.Advertised, resolution.Status);
			Assert.Null(resolution.Instance);
		}

		[Fact]
		public void LegacyDiscoveryChecksMachineAndCurrentUserContextsOnly()
		{
			List<(string? Sid, MsiInstallContext Context)> calls = new List<(string? Sid, MsiInstallContext Context)>();

			MsiProductResolution resolution = MsiProductRegistration.Resolve(
				ProductCodeD,
				null,
				null,
				null,
				() => true,
				(_, _, _, _) => throw new InvalidOperationException("Related products are not needed."),
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					calls.Add((userSid, context));
					Assert.Equal(CanonicalProductCodeB, productCode);
					Assert.Equal(0U, productIndex);
					installedContext = context;
					return ErrorNoMoreItems;
				},
				UnexpectedProductProperty,
				() => "S-1-5-21-current");

			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null), resolution);
			Assert.Equal(new[]
			{
				((string?)null, MsiInstallContext.Machine),
				("S-1-5-21-current", MsiInstallContext.UserManaged),
				("S-1-5-21-current", MsiInstallContext.UserUnmanaged),
			}, calls);
		}

		[Fact]
		public void RelatedProductsAreFilteredThroughPersistedContextAndSid()
		{
			MsiProductInstance wrongContext = new MsiProductInstance(RelatedProductCodeD.ToUpperInvariant(), MsiInstallContext.Machine, null);

			MsiProductResolution resolution = ResolveWithRows(MsiInstallContext.UserManaged, "S-1-5-21-current", new[] { wrongContext }, useRelatedProduct: true);

			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null), resolution);
		}

		[Fact]
		public void NativeGuidArgumentsUseUppercaseBracedFormat()
		{
			List<string> calls = new List<string>();
			MsiProductResolution resolution = MsiProductRegistration.Resolve(
				ProductCodeD.ToLowerInvariant(),
				RelatedProductCodeD.ToLowerInvariant(),
				MsiInstallContext.Machine,
				null,
				() => true,
				(string upgradeCode, uint reserved, uint productIndex, StringBuilder productCode) =>
				{
					calls.Add($"related:{upgradeCode}");
					if (productIndex == 0)
					{
						productCode.Append(RelatedProductCodeB);
						return ErrorSuccess;
					}
					return ErrorNoMoreItems;
				},
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					calls.Add($"products:{productCode}");
					installedContext = context;
					return ErrorNoMoreItems;
				},
				UnexpectedProductProperty,
				() => "unused");

			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null), resolution);
			Assert.Equal(new[]
			{
				$"products:{CanonicalProductCodeB}",
				$"related:{{{RelatedProductCodeD.ToUpperInvariant()}}}",
				$"products:{RelatedProductCodeB}",
				$"related:{{{RelatedProductCodeD.ToUpperInvariant()}}}",
			}, calls);
		}

		[Fact]
		public void MachineQueriesPassNullSidAndUserQueriesPassInjectedCurrentSid()
		{
			List<(string? Sid, MsiInstallContext Context)> calls = new List<(string? Sid, MsiInstallContext Context)>();
			MsiEnumProductsExDelegate enumProducts = (string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
			{
				calls.Add((userSid, context));
				installedContext = context;
				return ErrorNoMoreItems;
			};
			MsiEnumRelatedProductsDelegate enumRelated = (_, _, _, _) => throw new InvalidOperationException("Related products are not needed.");
			MsiGetProductInfoExDelegate getInfo = UnexpectedProductProperty;

			MsiProductRegistration.Resolve(ProductCodeD, null, MsiInstallContext.Machine, null, () => true, enumRelated, enumProducts, getInfo, () => "S-1-5-21-current");
			MsiProductRegistration.Resolve(ProductCodeD, null, MsiInstallContext.UserManaged, "S-1-5-21-current", () => true, enumRelated, enumProducts, getInfo, () => "S-1-5-21-current");

			Assert.Equal(new[]
			{
				((string?)null, MsiInstallContext.Machine),
				("S-1-5-21-current", MsiInstallContext.UserManaged),
			}, calls);
		}

		[Fact]
		public void SidAndPropertyBuffersRetryAfterErrorMoreData()
		{
			int enumCalls = 0;
			int propertyCalls = 0;
			List<uint> sidBufferLengths = new List<uint>();

			MsiProductResolution resolution = MsiProductRegistration.Resolve(
				ProductCodeD,
				null,
				MsiInstallContext.UserManaged,
				"S-1-5-21-current",
				() => true,
				(_, _, _, _) => throw new InvalidOperationException("Related products are not needed."),
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					enumCalls++;
					sidBufferLengths.Add(installedUserSidLength);
					installedContext = MsiInstallContext.UserManaged;
					if (productIndex == 1)
					{
						return ErrorNoMoreItems;
					}
					Assert.Equal(0U, productIndex);
					Assert.NotNull(installedUserSid);
					if (enumCalls == 1)
					{
						Assert.Equal(1, installedUserSid!.Capacity);
						installedUserSidLength = 16;
						return ErrorMoreData;
					}
					Assert.Equal(17, installedUserSid!.Capacity);
					installedProductCode.Append(CanonicalProductCodeB);
					installedUserSid.Append("S-1-5-21-current");
					installedUserSidLength = 16;
					return ErrorSuccess;
				},
				(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength) =>
				{
					propertyCalls++;
					Assert.Equal("State", property);
					if (propertyCalls == 1)
					{
						Assert.Equal(1, value.Capacity);
						valueLength = 1;
						return ErrorMoreData;
					}
					if (propertyCalls == 2)
					{
						Assert.Equal(2, value.Capacity);
						valueLength = 2;
						return ErrorMoreData;
					}
					Assert.Equal(3, value.Capacity);
					value.Append("05");
					valueLength = 2;
					return ErrorSuccess;
				},
				() => "S-1-5-21-current");

			Assert.Equal(MsiProductResolutionStatus.Installed, resolution.Status);
			Assert.Equal(3, enumCalls);
			Assert.Equal(new uint[] { 0, 17, 0 }, sidBufferLengths);
			Assert.Equal(3, propertyCalls);
		}

		[Fact]
		public void NativeResultCodesMapToClosedResolutionStatuses()
		{
			MsiProductResolution notInstalled = MsiProductRegistration.Resolve(
				ProductCodeD,
				null,
				MsiInstallContext.Machine,
				null,
				() => true,
				(_, _, _, _) => throw new InvalidOperationException("Related products are not needed."),
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					installedContext = context;
					return ErrorNoMoreItems;
				},
				UnexpectedProductProperty,
				() => "unused");
			Assert.Equal(MsiProductResolutionStatus.NotInstalled, notInstalled.Status);

			MsiProductResolution queryFailed = MsiProductRegistration.Resolve(
				ProductCodeD,
				null,
				MsiInstallContext.Machine,
				null,
				() => true,
				(_, _, _, _) => throw new InvalidOperationException("Related products are not needed."),
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					installedContext = context;
					return 5;
				},
				UnexpectedProductProperty,
				() => "unused");
			Assert.Equal(MsiProductResolutionStatus.QueryFailed, queryFailed.Status);
		}

		[Fact]
		public void ZeroRelatedInstalledInstancesReturnsNotInstalled()
		{
			MsiProductResolution resolution = ResolveWithRows(MsiInstallContext.Machine, null, Array.Empty<MsiProductInstance>(), useRelatedProduct: true);

			Assert.Equal(MsiProductResolutionStatus.NotInstalled, resolution.Status);
		}

		[Fact]
		public void OneRelatedInstalledInstanceReturnsThatReplacement()
		{
			MsiProductInstance replacement = new MsiProductInstance(RelatedProductCodeD.ToUpperInvariant(), MsiInstallContext.Machine, null);
			MsiProductResolution resolution = ResolveWithRows(MsiInstallContext.Machine, null, new[] { replacement }, useRelatedProduct: true);

			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.Installed, replacement), resolution);
		}

		[Fact]
		public void MultipleRelatedInstalledInstancesReturnAmbiguous()
		{
			MsiProductResolution resolution = MsiProductRegistration.Resolve(
				ProductCodeD,
				RelatedProductCodeD,
				MsiInstallContext.Machine,
				null,
				() => true,
				(string upgradeCode, uint reserved, uint productIndex, StringBuilder productCode) =>
				{
					string[] relatedProductCodes = { RelatedProductCodeB, SecondRelatedProductCodeB };
					if (productIndex >= relatedProductCodes.Length)
					{
						return ErrorNoMoreItems;
					}
					productCode.Append(relatedProductCodes[(int)productIndex]);
					return ErrorSuccess;
				},
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					installedContext = context;
					if (productCode == CanonicalProductCodeB || productIndex > 0)
					{
						return ErrorNoMoreItems;
					}
					installedProductCode.Append(productCode);
					return ErrorSuccess;
				},
				(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength) =>
				{
					if (valueLength == 0)
					{
						valueLength = 1;
						return ErrorMoreData;
					}
					value.Append("5");
					return ErrorSuccess;
				},
				() => "unused");

			Assert.Equal(new MsiProductResolution(MsiProductResolutionStatus.Ambiguous, null), resolution);
		}

		[Fact]
		public void VersionStringComesFromExactPersistedInstance()
		{
			MsiProductInstance instance = new MsiProductInstance(ProductCodeD.ToUpperInvariant(), MsiInstallContext.UserUnmanaged, "S-1-5-21-current");
			List<string> calls = new List<string>();

			string? version = MsiProductRegistration.ReadVersion(
				instance,
				() => true,
				(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength) =>
				{
					calls.Add($"{productCode}:{userSid}:{context}:{property}:{valueLength}");
					if (valueLength == 0)
					{
						valueLength = 15;
						return ErrorMoreData;
					}
					value.Append(" 2026.08 exact ");
					valueLength = 15;
					return ErrorSuccess;
				});

			Assert.Equal(" 2026.08 exact ", version);
			Assert.Equal(new[] { $"{CanonicalProductCodeB}:S-1-5-21-current:{MsiInstallContext.UserUnmanaged}:VersionString:0", $"{CanonicalProductCodeB}:S-1-5-21-current:{MsiInstallContext.UserUnmanaged}:VersionString:16" }, calls);
		}

		[Fact]
		public void QueryFailureIsDistinctFromNotInstalled()
		{
			MsiProductResolution notInstalled = ResolveWithRows(MsiInstallContext.Machine, null, Array.Empty<MsiProductInstance>());
			Assert.Equal(MsiProductResolutionStatus.NotInstalled, notInstalled.Status);

			MsiProductResolution failed = MsiProductRegistration.Resolve(
				ProductCodeD,
				null,
				MsiInstallContext.Machine,
				null,
				() => true,
				(_, _, _, _) => throw new InvalidOperationException("Related products are not needed."),
				(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength) =>
				{
					installedContext = MsiInstallContext.Machine;
					if (productIndex > 0)
					{
						return ErrorNoMoreItems;
					}
					installedProductCode.Append(CanonicalProductCodeB);
					return ErrorSuccess;
				},
				(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength) => 5,
				() => "unused");

			Assert.Equal(MsiProductResolutionStatus.QueryFailed, failed.Status);
		}
	}
}
