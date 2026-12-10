// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Security.Claims;
using System.Text.Json;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Authentication.JwtBearer;

namespace Jupiter
{
	/// <summary>
	/// Turns a token's resources claim, a list of {"resource_id": "...", "permission": ["..."]}, into simple claims that
	/// policies can match: one resource-permission claim per permission, valued resource_id#permission.
	/// Used by schemes with ResourcePermissions set.
	/// </summary>
	public static class ResourcePermissionClaims
	{
		public const string ResourcesClaim = "resources";
		public const string ResourcePermissionClaim = "resource-permission";

		public static Task OnTokenValidatedAsync(TokenValidatedContext context)
		{
			if (context.Principal?.Identity is ClaimsIdentity identity)
			{
				AddTo(identity);
			}
			return Task.CompletedTask;
		}

		public static void AddTo(ClaimsIdentity identity)
		{
			// a token can't carry resource-permission claims of its own; only what its resources claim says counts.
			// Policies match claim types trimmed and ignoring case, so drop every claim that would match that way.
			foreach (Claim existing in identity.Claims.Where(claim => string.Equals(claim.Type.Trim(), ResourcePermissionClaim, StringComparison.OrdinalIgnoreCase)).ToList())
			{
				identity.RemoveClaim(existing);
			}

			string issuer = identity.Claims.FirstOrDefault()?.Issuer ?? ClaimsIdentity.DefaultIssuer;
			HashSet<string> values = new HashSet<string>();
			foreach (Claim claim in identity.FindAll(ResourcesClaim))
			{
				foreach (string value in Parse(claim.Value))
				{
					values.Add(value);
				}
			}
			foreach (string value in values)
			{
				identity.AddClaim(new Claim(ResourcePermissionClaim, value, ClaimValueTypes.String, issuer));
			}
		}

		// one claim holds either a single resource object or the whole list, depending on how the token handler split the array
		private static IEnumerable<string> Parse(string json)
		{
			JsonDocument document;
			try
			{
				document = JsonDocument.Parse(json);
			}
			catch (JsonException)
			{
				yield break;
			}

			using (document)
			{
				JsonElement root = document.RootElement;
				IEnumerable<JsonElement> resources = root.ValueKind == JsonValueKind.Array ? root.EnumerateArray().ToList() : new List<JsonElement> { root };
				foreach (JsonElement resource in resources)
				{
					if (resource.ValueKind != JsonValueKind.Object
						|| !resource.TryGetProperty("resource_id", out JsonElement id) || id.ValueKind != JsonValueKind.String
						|| !resource.TryGetProperty("permission", out JsonElement permissions) || permissions.ValueKind != JsonValueKind.Array)
					{
						continue;
					}
					string? resourceId = id.GetString();
					if (string.IsNullOrEmpty(resourceId))
					{
						continue;
					}
					foreach (JsonElement permission in permissions.EnumerateArray())
					{
						string? name = permission.ValueKind == JsonValueKind.String ? permission.GetString() : null;
						if (!string.IsNullOrEmpty(name))
						{
							yield return $"{resourceId}#{name}";
						}
					}
				}
			}
		}
	}
}
