// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;

namespace UnrealToolbox
{
	internal enum MsiInstallState
	{
		NotUsed = -7,
		BadConfig = -6,
		Incomplete = -5,
		SourceAbsent = -4,
		MoreData = -3,
		InvalidArg = -2,
		Unknown = -1,
		Advertised = 1,
		Absent = 2,
		Local = 3,
		Source = 4,
		Default = 5
	}

	[Flags]
	internal enum MsiInstallContext
	{
		None = 0,
		UserManaged = 1,
		UserUnmanaged = 2,
		Machine = 4,
	}

	internal delegate MsiInstallState MsiProductStateQuery(string productCode);
	internal delegate uint MsiEnumRelatedProductsDelegate(string upgradeCode, uint reserved, uint productIndex, StringBuilder productCode);
	internal delegate uint MsiEnumProductsExDelegate(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength);
	internal delegate uint MsiGetProductInfoExDelegate(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength);
	internal sealed record MsiProductInstance(string ProductCode, MsiInstallContext Context, string? UserSid);
	internal enum MsiProductResolutionStatus { Installed, NotInstalled, Ambiguous, QueryFailed, Advertised }
	internal sealed record MsiProductResolution(MsiProductResolutionStatus Status, MsiProductInstance? Instance);
	internal delegate string? MsiCurrentUserSidProvider();
	internal delegate MsiProductResolution MsiProductResolver(string productCode, string? upgradeCode, MsiInstallContext? context, string? userSid);
	internal delegate string? MsiProductVersionReader(MsiProductInstance instance);

	internal static class MsiProductRegistration
	{
		const uint ErrorSuccess = 0;
		const uint ErrorMoreData = 234;
		const uint ErrorNoMoreItems = 259;
		const uint ErrorUnknownProduct = 1605;
		const string ProductStateProperty = "State";
		const string VersionStringProperty = "VersionString";

		enum ProductPropertyResult
		{
			Success,
			NotInstalled,
			QueryFailed,
		}

		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern MsiInstallState MsiQueryProductStateW(string productCode);

#pragma warning disable CA1838 // Keep StringBuilder for these infrequent MSI buffer calls and their injectable test delegates.
		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern uint MsiEnumRelatedProductsW(string upgradeCode, uint reserved, uint productIndex, StringBuilder productCode);

		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern uint MsiEnumProductsExW(string? productCode, string? userSid, MsiInstallContext context, uint productIndex, StringBuilder installedProductCode, out MsiInstallContext installedContext, StringBuilder? installedUserSid, ref uint installedUserSidLength);

		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern uint MsiGetProductInfoExW(string productCode, string? userSid, MsiInstallContext context, string property, StringBuilder value, ref uint valueLength);
#pragma warning restore CA1838

		internal static bool IsInstalled(string productCode)
		{
			return IsInstalled(productCode, OperatingSystem.IsWindows, MsiQueryProductStateW);
		}

		internal static bool IsInstalled(string productCode, Func<bool> isWindows, MsiProductStateQuery query)
		{
			if (!isWindows())
			{
				return false;
			}

			if (!MsiProductCode.TryNormalize(productCode, out string normalizedProductCode))
			{
				return false;
			}

			string nativeProductCode = $"{{{normalizedProductCode}}}";
			return query(nativeProductCode) == MsiInstallState.Default;
		}

		internal static MsiProductResolution Resolve(string productCode, string? upgradeCode, MsiInstallContext? context, string? userSid)
		{
			return Resolve(productCode, upgradeCode, context, userSid, OperatingSystem.IsWindows, MsiEnumRelatedProductsW, MsiEnumProductsExW, MsiGetProductInfoExW, GetCurrentUserSid);
		}

		internal static MsiProductResolution Resolve(
			string productCode,
			string? upgradeCode,
			MsiInstallContext? context,
			string? userSid,
			Func<bool> isWindows,
			MsiEnumRelatedProductsDelegate enumRelatedProducts,
			MsiEnumProductsExDelegate enumProductsEx,
			MsiGetProductInfoExDelegate getProductInfoEx,
			MsiCurrentUserSidProvider currentUserSidProvider)
		{
			if (!isWindows() || !TryToNativeGuid(productCode, out string nativeProductCode) || !TryGetSearchContexts(context, userSid, currentUserSidProvider, out IReadOnlyList<MsiProductInstance> searchContexts))
			{
				return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
			}

			MsiProductResolution exactResolution = ResolveProductCode(nativeProductCode, searchContexts, enumProductsEx, getProductInfoEx);
			if (exactResolution.Status != MsiProductResolutionStatus.NotInstalled || String.IsNullOrWhiteSpace(upgradeCode))
			{
				return exactResolution;
			}

			if (!TryToNativeGuid(upgradeCode, out string nativeUpgradeCode))
			{
				return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
			}

			List<MsiProductInstance> relatedInstances = new List<MsiProductInstance>();
			bool hasAdvertisedInstance = false;
			for (uint productIndex = 0; ; productIndex++)
			{
				StringBuilder relatedProductCode = new StringBuilder(39);
				relatedProductCode.Length = 0;
				uint result = enumRelatedProducts(nativeUpgradeCode, 0, productIndex, relatedProductCode);
				if (result == ErrorNoMoreItems)
				{
					break;
				}
				if (result != ErrorSuccess || !TryToNativeGuid(relatedProductCode.ToString(), out string nativeRelatedProductCode))
				{
					return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
				}

				MsiProductResolution relatedResolution = ResolveProductCode(nativeRelatedProductCode, searchContexts, enumProductsEx, getProductInfoEx);
				if (relatedResolution.Status == MsiProductResolutionStatus.QueryFailed || relatedResolution.Status == MsiProductResolutionStatus.Ambiguous)
				{
					return relatedResolution;
				}
				if (relatedResolution.Instance != null)
				{
					relatedInstances.Add(relatedResolution.Instance);
				}
				else if (relatedResolution.Status == MsiProductResolutionStatus.Advertised)
				{
					hasAdvertisedInstance = true;
				}
			}

			return CreateResolution(relatedInstances, hasAdvertisedInstance);
		}

		internal static string? ReadVersion(MsiProductInstance instance)
		{
			return ReadVersion(instance, OperatingSystem.IsWindows, MsiGetProductInfoExW);
		}

		internal static string? ReadPackageCode(MsiProductInstance instance)
			=> ReadPackageCode(instance, OperatingSystem.IsWindows, MsiGetProductInfoExW);

		internal static string? ReadPackageCode(MsiProductInstance instance, Func<bool> isWindows, MsiGetProductInfoExDelegate getProductInfoEx)
		{
			if (!isWindows() || !TryToNativeGuid(instance.ProductCode, out string nativeProductCode) || !IsValidInstance(instance))
			{
				return null;
			}
			ProductPropertyResult result = TryReadProductProperty(nativeProductCode, instance.UserSid, instance.Context, "PackageCode", getProductInfoEx, out string? packageCode);
			return result == ProductPropertyResult.Success && MsiProductCode.TryNormalize(packageCode, out string normalized) ? normalized : null;
		}

		internal static string? ReadVersion(MsiProductInstance instance, Func<bool> isWindows, MsiGetProductInfoExDelegate getProductInfoEx)
		{
			if (!isWindows() || !TryToNativeGuid(instance.ProductCode, out string nativeProductCode) || !IsValidInstance(instance))
			{
				return null;
			}

			ProductPropertyResult result = TryReadProductProperty(nativeProductCode, instance.UserSid, instance.Context, VersionStringProperty, getProductInfoEx, out string? version);
			return result == ProductPropertyResult.Success && !String.IsNullOrWhiteSpace(version) ? version : null;
		}

		static MsiProductResolution ResolveProductCode(string nativeProductCode, IReadOnlyList<MsiProductInstance> searchContexts, MsiEnumProductsExDelegate enumProductsEx, MsiGetProductInfoExDelegate getProductInfoEx)
		{
			List<MsiProductInstance> instances = new List<MsiProductInstance>();
			bool hasAdvertisedInstance = false;
			foreach (MsiProductInstance searchContext in searchContexts)
			{
				if (!TryFindDefaultInstances(nativeProductCode, searchContext, enumProductsEx, getProductInfoEx, instances, ref hasAdvertisedInstance))
				{
					return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
				}
			}
			return CreateResolution(instances, hasAdvertisedInstance);
		}

		static MsiProductResolution CreateResolution(IReadOnlyList<MsiProductInstance> instances, bool hasAdvertisedInstance = false)
		{
			if (instances.Count == 0)
			{
				return new MsiProductResolution(hasAdvertisedInstance ? MsiProductResolutionStatus.Advertised : MsiProductResolutionStatus.NotInstalled, null);
			}
			if (instances.Count == 1)
			{
				return new MsiProductResolution(MsiProductResolutionStatus.Installed, instances[0]);
			}
			return new MsiProductResolution(MsiProductResolutionStatus.Ambiguous, null);
		}

		static bool TryFindDefaultInstances(string nativeProductCode, MsiProductInstance searchContext, MsiEnumProductsExDelegate enumProductsEx, MsiGetProductInfoExDelegate getProductInfoEx, List<MsiProductInstance> instances, ref bool hasAdvertisedInstance)
		{
			for (uint productIndex = 0; ; productIndex++)
			{
				StringBuilder installedProductCode = new StringBuilder(39);
				installedProductCode.Length = 0;
				StringBuilder installedUserSid = new StringBuilder(1);
				installedUserSid.Length = 0;
				uint installedUserSidLength = 0;
				uint previousRequiredLength = 0;
				MsiInstallContext installedContext;
				uint result;
				for (;;)
				{
					installedProductCode.Clear();
					result = enumProductsEx(nativeProductCode, searchContext.UserSid, searchContext.Context, productIndex, installedProductCode, out installedContext, installedUserSid, ref installedUserSidLength);
					if (result != ErrorMoreData)
					{
						break;
					}
					if (installedUserSidLength == 0 || installedUserSidLength <= previousRequiredLength)
					{
						return false;
					}
					try
					{
						previousRequiredLength = installedUserSidLength;
						installedUserSid = new StringBuilder(checked((int)installedUserSidLength + 1));
						installedUserSidLength = (uint)installedUserSid.Capacity;
					}
					catch (OverflowException)
					{
						return false;
					}
				}

				if (result == ErrorNoMoreItems)
				{
					return true;
				}
				if (result != ErrorSuccess || !MsiProductCode.TryNormalize(installedProductCode.ToString(), out string normalizedProductCode))
				{
					return false;
				}

				string? actualUserSid = String.IsNullOrEmpty(installedUserSid.ToString()) ? null : installedUserSid.ToString();
				if (!String.Equals($"{{{normalizedProductCode}}}", nativeProductCode, StringComparison.Ordinal))
				{
					return false;
				}
				if (installedContext != searchContext.Context || !String.Equals(actualUserSid, searchContext.UserSid, StringComparison.Ordinal))
				{
					continue;
				}

				ProductPropertyResult stateResult = TryReadProductProperty(nativeProductCode, searchContext.UserSid, searchContext.Context, ProductStateProperty, getProductInfoEx, out string? stateValue);
				if (stateResult == ProductPropertyResult.QueryFailed)
				{
					return false;
				}
				if (stateResult == ProductPropertyResult.NotInstalled)
				{
					continue;
				}
				if (!Int32.TryParse(stateValue, NumberStyles.Integer, CultureInfo.InvariantCulture, out int state))
				{
					return false;
				}
				if (state == (int)MsiInstallState.Default)
				{
					instances.Add(new MsiProductInstance(normalizedProductCode, searchContext.Context, searchContext.UserSid));
				}
				else if (state == (int)MsiInstallState.Advertised)
				{
					hasAdvertisedInstance = true;
				}
			}
		}

		static ProductPropertyResult TryReadProductProperty(string nativeProductCode, string? userSid, MsiInstallContext context, string property, MsiGetProductInfoExDelegate getProductInfoEx, out string? value)
		{
			value = null;
			StringBuilder sizingBuffer = new StringBuilder(1);
			sizingBuffer.Length = 0;
			uint requiredLength = 0;
			uint sizingResult = getProductInfoEx(nativeProductCode, userSid, context, property, sizingBuffer, ref requiredLength);
			if (sizingResult == ErrorUnknownProduct)
			{
				return ProductPropertyResult.NotInstalled;
			}
			if (sizingResult == ErrorSuccess && requiredLength == 0)
			{
				value = String.Empty;
				return ProductPropertyResult.Success;
			}
			if (sizingResult != ErrorMoreData || requiredLength == 0)
			{
				return ProductPropertyResult.QueryFailed;
			}

			int capacity;
			try
			{
				capacity = checked((int)requiredLength + 1);
			}
			catch (OverflowException)
			{
				return ProductPropertyResult.QueryFailed;
			}

			uint previousRequiredLength = requiredLength;
			for (;;)
			{
				StringBuilder valueBuffer = new StringBuilder(capacity);
				uint valueLength = (uint)valueBuffer.Capacity;
				uint valueResult = getProductInfoEx(nativeProductCode, userSid, context, property, valueBuffer, ref valueLength);
				if (valueResult == ErrorUnknownProduct)
				{
					return ProductPropertyResult.NotInstalled;
				}
				if (valueResult == ErrorSuccess)
				{
					value = valueBuffer.ToString();
					return ProductPropertyResult.Success;
				}
				if (valueResult != ErrorMoreData || valueLength <= previousRequiredLength)
				{
					return ProductPropertyResult.QueryFailed;
				}
				try
				{
					capacity = checked((int)valueLength + 1);
				}
				catch (OverflowException)
				{
					return ProductPropertyResult.QueryFailed;
				}
				previousRequiredLength = valueLength;
			}
		}

		static bool TryGetSearchContexts(MsiInstallContext? context, string? userSid, MsiCurrentUserSidProvider currentUserSidProvider, out IReadOnlyList<MsiProductInstance> searchContexts)
		{
			searchContexts = Array.Empty<MsiProductInstance>();
			if (context.HasValue)
			{
				if (context.Value == MsiInstallContext.Machine)
				{
					if (userSid != null)
					{
						return false;
					}
					searchContexts = new[] { new MsiProductInstance(String.Empty, MsiInstallContext.Machine, null) };
					return true;
				}
				if (context.Value != MsiInstallContext.UserManaged && context.Value != MsiInstallContext.UserUnmanaged)
				{
					return false;
				}

				string? currentUserSid = currentUserSidProvider();
				if (String.IsNullOrWhiteSpace(userSid) || String.IsNullOrWhiteSpace(currentUserSid) || !String.Equals(userSid, currentUserSid, StringComparison.Ordinal))
				{
					return false;
				}
				searchContexts = new[] { new MsiProductInstance(String.Empty, context.Value, currentUserSid) };
				return true;
			}

			if (userSid != null)
			{
				return false;
			}
			string? legacyCurrentUserSid = currentUserSidProvider();
			if (String.IsNullOrWhiteSpace(legacyCurrentUserSid))
			{
				return false;
			}
			searchContexts = new[]
			{
				new MsiProductInstance(String.Empty, MsiInstallContext.Machine, null),
				new MsiProductInstance(String.Empty, MsiInstallContext.UserManaged, legacyCurrentUserSid),
				new MsiProductInstance(String.Empty, MsiInstallContext.UserUnmanaged, legacyCurrentUserSid),
			};
			return true;
		}

		static bool IsValidInstance(MsiProductInstance instance)
		{
			if (instance.Context == MsiInstallContext.Machine)
			{
				return instance.UserSid == null;
			}
			return (instance.Context == MsiInstallContext.UserManaged || instance.Context == MsiInstallContext.UserUnmanaged)
				&& !String.IsNullOrWhiteSpace(instance.UserSid);
		}

		static bool TryToNativeGuid(string value, out string nativeGuid)
		{
			nativeGuid = String.Empty;
			if (!MsiProductCode.TryNormalize(value, out string normalizedGuid))
			{
				return false;
			}
			nativeGuid = $"{{{normalizedGuid}}}";
			return true;
		}

		internal static string? GetCurrentUserSid()
		{
			if (!OperatingSystem.IsWindows())
			{
				return null;
			}
			using WindowsIdentity identity = WindowsIdentity.GetCurrent();
			return identity.User?.Value;
		}
	}
}
