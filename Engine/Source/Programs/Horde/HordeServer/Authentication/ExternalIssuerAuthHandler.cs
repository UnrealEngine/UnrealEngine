// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IdentityModel.Tokens.Jwt;
using System.Linq;
using System.Security.Claims;
using System.Threading.Tasks;
using EpicGames.Horde.Users;
using HordeServer.Acls;
using HordeServer.Server;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authentication;
using Microsoft.AspNetCore.Authentication.JwtBearer;
using Microsoft.Extensions.Caching.Memory;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.IdentityModel.Tokens;

namespace HordeServer.Authentication
{
	/// <summary>
	/// Accepts RS256 bearer tokens from an external OIDC issuer configured through <see cref="ServerSettings.ExternalIssuers"/>.
	/// The resulting principal only carries claims derived by Horde, never claims copied from the token: the external subject,
	/// the matching Horde user, and the external roles assigned to the subject in the global config.
	/// </summary>
	public class ExternalIssuerAuthHandler
	{
		// Caches the Horde user id for each external subject, to avoid a database write on every request.
		// Keys include the subject prefix, so one cache is shared between issuers.
		static readonly MemoryCache s_userIdCache = new MemoryCache(new MemoryCacheOptions { SizeLimit = 10000 });
		static readonly TimeSpan s_userIdCacheTime = TimeSpan.FromMinutes(10.0);

		static readonly JwtSecurityTokenHandler s_tokenReader = new JwtSecurityTokenHandler();

		// Tolerance for clock differences with the issuer. The framework default of five minutes would extend every token's life.
		static readonly TimeSpan s_clockSkew = TimeSpan.FromMinutes(1.0);

		readonly ExternalIssuerConfig _config;
		readonly bool _requireHttpsMetadata;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="config">Issuer to accept tokens from</param>
		/// <param name="requireHttpsMetadata">Whether the discovery document must be fetched over HTTPS</param>
		public ExternalIssuerAuthHandler(ExternalIssuerConfig config, bool requireHttpsMetadata)
		{
			_config = config;
			_requireHttpsMetadata = requireHttpsMetadata;
		}

		/// <summary>
		/// Registers a JWT bearer scheme for this issuer
		/// </summary>
		/// <param name="authBuilder">Authentication builder</param>
		public void AddConfiguration(AuthenticationBuilder authBuilder)
		{
			authBuilder.AddJwtBearer(_config.AuthenticationScheme, ConfigureOptions);
		}

		/// <summary>
		/// Configures JWT bearer options to validate tokens from this issuer
		/// </summary>
		/// <param name="options">Options to configure</param>
		public void ConfigureOptions(JwtBearerOptions options)
		{
			options.Authority = _config.Issuer;
			if (!String.IsNullOrEmpty(_config.MetadataAddress))
			{
				options.MetadataAddress = _config.MetadataAddress;
			}
			options.RequireHttpsMetadata = _requireHttpsMetadata;
			options.MapInboundClaims = false;
			options.Events = new JwtBearerEvents() { OnMessageReceived = OnMessageReceivedAsync, OnAuthenticationFailed = OnAuthenticationFailedAsync, OnTokenValidated = OnTokenValidatedAsync };

			TokenValidationParameters parameters = options.TokenValidationParameters;
			parameters.ValidIssuer = _config.Issuer;
			parameters.ValidateIssuer = true;
			parameters.ValidAudience = _config.Audience;
			parameters.ValidateAudience = true;
			parameters.RequireExpirationTime = true;
			parameters.ValidateLifetime = true;
			parameters.ClockSkew = s_clockSkew;
			parameters.RequireSignedTokens = true;
			parameters.ValidateIssuerSigningKey = true;

			options.TokenHandlers.Clear();
			options.TokenHandlers.Add(new ExternalJwtAuthHandler.StrictTokenHandler() { MapInboundClaims = false });
		}

		// Only handle bearer tokens that claim to come from this issuer. Other schemes share the "Bearer" prefix, and checking
		// the unvalidated issuer first avoids fetching this issuer's keys (and logging a failure) for their tokens.
		Task OnMessageReceivedAsync(MessageReceivedContext context)
		{
			string? token = GetBearerToken(context.Request.Headers.Authorization);
			if (token == null || !String.Equals(TryReadIssuer(token), _config.Issuer, StringComparison.Ordinal))
			{
				context.NoResult();
			}
			else
			{
				context.Token = token;
			}
			return Task.CompletedTask;
		}

		// A token that fails signature, issuer, audience or lifetime validation arrives here. Without this the caller only sees a bare
		// 401. The token itself is not logged: the message names what failed, and IdentityModel hides the token in it unless its PII
		// logging is turned on.
		Task OnAuthenticationFailedAsync(AuthenticationFailedContext context)
		{
			ILogger<ExternalIssuerAuthHandler>? logger = context.HttpContext.RequestServices.GetService<ILogger<ExternalIssuerAuthHandler>>();
			logger?.LogWarning("External issuer '{Issuer}' rejected a token: {Error}", _config.Name, context.Exception.Message);
			return Task.CompletedTask;
		}

		async Task OnTokenValidatedAsync(TokenValidatedContext context)
		{
			ILogger<ExternalIssuerAuthHandler>? logger = context.HttpContext.RequestServices.GetService<ILogger<ExternalIssuerAuthHandler>>();

			if (context.SecurityToken is not JwtSecurityToken token)
			{
				context.Fail("Unable to read access token");
				return;
			}

			string? error = CheckToken(token, _config, DateTime.UtcNow);
			if (error != null)
			{
				logger?.LogWarning("External issuer '{Issuer}' rejected a token: {Error}", _config.Name, error);
				context.Fail(error);
				return;
			}

			string externalSubject = GetExternalSubject(_config, token.Subject);

			IServiceProvider serviceProvider = context.HttpContext.RequestServices;
			if (!s_userIdCache.TryGetValue(externalSubject, out UserId userId))
			{
				IUserCollection userCollection = serviceProvider.GetRequiredService<IUserCollection>();
				try
				{
					// The user collection finds logins without regard to case, so a subject that differs only in case from one that already has
					// a user would share that user, and anything an ACL grants it directly. Roles are matched exactly. Look first, because
					// adding a user also updates the one it finds. A hidden user is not found by the lookup, so a pattern that admits two
					// subjects that differ only in case can still update one.
					IUser? existing = await userCollection.FindUserByLoginAsync(externalSubject, context.HttpContext.RequestAborted);
					IUser user = existing ?? await userCollection.FindOrAddUserByLoginAsync(externalSubject, GetDisplayName(token, _config), null, context.HttpContext.RequestAborted);
					if (!String.Equals(user.Login, externalSubject, StringComparison.Ordinal))
					{
						logger?.LogWarning("External issuer '{Issuer}' rejected a token: subject '{Subject}' differs only in case from an existing user", _config.Name, externalSubject);
						context.Fail("Token subject differs only in case from an existing user");
						return;
					}
					userId = user.Id;
				}
				catch (OperationCanceledException) when (context.HttpContext.RequestAborted.IsCancellationRequested)
				{
					// A disconnected client is not an authentication failure
					context.NoResult();
					return;
				}
				s_userIdCache.Set(externalSubject, userId, new MemoryCacheEntryOptions { Size = 1, AbsoluteExpirationRelativeToNow = s_userIdCacheTime });
			}

			GlobalConfig globalConfig = serviceProvider.GetRequiredService<IOptionsMonitor<GlobalConfig>>().CurrentValue;
			context.Principal = new ClaimsPrincipal(CreateIdentity(externalSubject, userId, globalConfig.FindExternalRolesForSubject(externalSubject), _config.AuthenticationScheme, globalConfig.FindExternalAccountOwner(externalSubject)));
		}

		/// <summary>
		/// Gets the token from an "Authorization: Bearer" header value
		/// </summary>
		internal static string? GetBearerToken(string? authorization)
		{
			const string Prefix = "Bearer ";
			if (authorization != null && authorization.StartsWith(Prefix, StringComparison.OrdinalIgnoreCase))
			{
				string token = authorization.Substring(Prefix.Length).Trim();
				if (token.Length > 0)
				{
					return token;
				}
			}
			return null;
		}

		/// <summary>
		/// Reads the issuer of a JWT without validating it
		/// </summary>
		internal static string? TryReadIssuer(string token)
		{
			if (!s_tokenReader.CanReadToken(token))
			{
				return null;
			}
			try
			{
				return s_tokenReader.ReadJwtToken(token).Issuer;
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				// Anything that cannot be read as a token is not this issuer's. This runs for every bearer token, including those of other
				// schemes, and an exception here would fail them all.
				return null;
			}
		}

		/// <summary>
		/// Checks the issuer-specific requirements on a token whose signature, issuer, audience and lifetime have been validated
		/// </summary>
		/// <returns>A description of the failure, or null if the token is acceptable</returns>
		internal static string? CheckToken(JwtSecurityToken token, ExternalIssuerConfig config, DateTime utcNow)
		{
			if (String.IsNullOrEmpty(token.Subject))
			{
				return "Token has no subject";
			}

			// Before any user is created for the subject
			if (!config.IsSubjectAllowed(token.Subject))
			{
				return "Token subject does not match the allowed subject pattern";
			}

			foreach ((string type, string value) in config.RequiredClaims)
			{
				if (!token.Claims.Any(x => x.Type == type && String.Equals(x.Value, value, StringComparison.OrdinalIgnoreCase)))
				{
					return $"Token does not have the required claim {type}={value}";
				}
			}

			if (config.MaxTokenAge != null)
			{
				if (!token.Claims.Any(x => x.Type == JwtRegisteredClaimNames.Iat))
				{
					return "Token has no issued-at time";
				}
				if (token.IssuedAt > utcNow + s_clockSkew)
				{
					// A future issue time would otherwise give the token a negative age, which passes the maximum age check
					return "Token was issued in the future";
				}
				if (utcNow - token.IssuedAt > config.MaxTokenAge.Value)
				{
					return $"Token was issued more than {config.MaxTokenAge.Value} ago";
				}
			}

			return null;
		}

		/// <summary>
		/// Gets the external subject for a token subject, in the form "{prefix}:{subject}"
		/// </summary>
		internal static string GetExternalSubject(ExternalIssuerConfig config, string subject)
			=> $"{config.EffectiveSubjectPrefix}:{subject}";

		static string? GetDisplayName(JwtSecurityToken token, ExternalIssuerConfig config)
		{
			foreach (string nameClaim in config.EffectiveNameClaims)
			{
				string? name = token.Claims.FirstOrDefault(x => x.Type == nameClaim)?.Value;
				if (!String.IsNullOrEmpty(name))
				{
					return name;
				}
			}
			return null;
		}

		/// <summary>
		/// Creates the identity for an authenticated external subject
		/// </summary>
		/// <param name="externalSubject">The subject, in the form "{prefix}:{subject}"</param>
		/// <param name="userId">Id of the Horde user for the subject</param>
		/// <param name="roles">External roles that the subject holds</param>
		/// <param name="authenticationType">Name of the scheme that authenticated the subject</param>
		/// <param name="ownerLogin">Login of the user who owns the subject, if the global config names one</param>
		internal static ClaimsIdentity CreateIdentity(string externalSubject, UserId userId, IReadOnlyList<ExternalRoleConfig> roles, string authenticationType, string? ownerLogin = null)
		{
			List<Claim> claims = new List<Claim>();
			claims.Add(new Claim(ClaimTypes.Name, externalSubject));
			claims.Add(new Claim(HordeClaimTypes.Version, HordeClaimTypes.CurrentVersion));
			claims.Add(new Claim(HordeClaimTypes.UserId, userId.ToString()));
			claims.Add(new Claim(HordeClaimTypes.User, externalSubject));
			claims.Add(new Claim(HordeClaimTypes.ExternalSubject, externalSubject));
			if (!String.IsNullOrEmpty(ownerLogin))
			{
				claims.Add(new Claim(HordeClaimTypes.ExternalOwner, ownerLogin));
			}

			foreach (ExternalRoleConfig role in roles)
			{
				claims.Add(new Claim(HordeClaimTypes.ExternalRole, role.Id));
				foreach (AclClaimConfig claim in role.Claims)
				{
					claims.Add(claim.ToClaim());
				}
			}

			return new ClaimsIdentity(claims, authenticationType);
		}
	}
}
