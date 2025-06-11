// Copyright Epic Games, Inc. All Rights Reserved.

using DatasmithRhino.ExportContext;
using DatasmithRhino.Utils;
using Rhino.DocObjects;
using System.Collections.Generic;
using System.Drawing;
using System;
using Rhino;
using Rhino.Geometry;

namespace DatasmithRhino.ElementExporters
{
	public class DatasmithRhinoMaterialExporter : IDatasmithRhinoElementExporter<DatasmithRhinoMaterialExporter, DatasmithMaterialInfo>
	{
		///// BEGIN IDatasmithRhinoElementExporter Interface /////

		protected override int GetElementsToSynchronizeCount()
		{
			return ExportContext.MaterialHashToMaterialInfo.Count;
		}

		protected override IEnumerable<DatasmithMaterialInfo> GetElementsToSynchronize()
		{
			return ExportContext.MaterialHashToMaterialInfo.Values;
		}

		protected override FDatasmithFacadeElement CreateElement(DatasmithMaterialInfo ElementInfo)
		{
			FDatasmithFacadeUEPbrMaterial DatasmithMaterial = new FDatasmithFacadeUEPbrMaterial(ElementInfo.Name);
			DatasmithMaterial.SetLabel(ElementInfo.UniqueLabel);

			ParseMaterial(DatasmithMaterial, ElementInfo.RhinoMaterial);

			return DatasmithMaterial;
		}

		protected override void AddElement(DatasmithMaterialInfo ElementInfo)
		{
			DatasmithScene.AddMaterial(ElementInfo.ExportedMaterial);
		}

		protected override void ModifyElement(DatasmithMaterialInfo ElementInfo)
		{
			// There is currently no way to edit the material graph of a UEPbrMaterial,
			// That means we must replace the existing material with a new material instead of updating it.
			DeleteElement(ElementInfo);
			ElementInfo.SetExportedElement(CreateElement(ElementInfo));
			AddElement(ElementInfo);
		}

		protected override void DeleteElement(DatasmithMaterialInfo ElementInfo)
		{
			DatasmithScene.RemoveMaterial(ElementInfo.ExportedMaterial);
		}

		///// END IDatasmithRhinoElementExporter Interface /////

		private void ParseMaterial(FDatasmithFacadeUEPbrMaterial DSMaterial, Material RhinoMaterial)
		{
			// Default values for legacy materials. Then, each material type could 
			// replace some of these values in different ways 
			Color DiffuseColor = RhinoMaterial.DiffuseColor;
			float Roughness = 1f - (float) RhinoMaterial.Reflectivity;
			float Metallic = (float) (RhinoMaterial.Shine / Material.MaxShine);
			float Alpha = (float) (1f - RhinoMaterial.Transparency);
			float IOR = 1f;
			float EmissivePower = 0;
			
			// Rhino has multiple material types, some with reflective PBR and some with special
			// case rendering (like medium scattering, etc). Many of these materials are not 1:1 translatable
			// to a Datasmith Material, so we apply some custom transformation to make it look similar and
			// also log warnings for user visibility
			switch (RhinoMaterial.RenderMaterial.TypeName)
			{
				case "Blend":
					RhinoApp.WriteLine($"Warning. Blend Material ({RhinoMaterial.Name}) export not supported at the time.");

				break;
				case "Custom":
					// No Special Behavior
				break;
				case "Double Sided":
					// Rhino Double Sided materials are actually 2 different materials, so we only export one
					// A different implementation would require to duplicate the geometry per face (possibly todo?)
					RhinoApp.WriteLine($"Warning. Double Sided Material ({RhinoMaterial.Name}) would export only the front side as single.");
				break;
				case "Emission":
					// The Rhino SDK doesn't seem to have a way to extract the emission intensity
					// from emissive materials, only the color
					RhinoApp.WriteLine($"Warning. Emission Material ({RhinoMaterial.Name}) would export with Intensity 1.");
					EmissivePower = 1;
					DiffuseColor = RhinoMaterial.EmissionColor;
				break;
				case "Gem":
					RhinoApp.WriteLine($"Warning. Gem Material ({RhinoMaterial.Name}) is partially supported.");
					DiffuseColor = RhinoMaterial.TransparentColor;
					IOR = (float)RhinoMaterial.IndexOfRefraction;
					// not real value, but avoids the material being invisible in Unreal
					// the Rhino material doesn't have any translatable value from Gem to Alpha
					Alpha = 0.1f;
					Metallic = 0;
					Roughness = 0;
				break;
				case "Glass":
					RhinoApp.WriteLine($"Warning. Glass Material ({RhinoMaterial.Name}) is partially supported.");
					DiffuseColor = RhinoMaterial.TransparentColor;
					IOR = (float)RhinoMaterial.IndexOfRefraction;
					// Glass use Shine for "clarity", and while it's not the same as alpha, it's the closest
					// we can get from this Shader
					Alpha = (float)RhinoMaterial.Shine / 255f;
					Metallic = 0;
					Roughness = 0;
				break;
				case "Metal":
					DiffuseColor = RhinoMaterial.SpecularColor;
					Metallic = 1;
				break;
				case "Paint":
					Metallic = 0;
				break;
				case "Physically Based":
					// PBR Materials were introduced in Rhino 7, and only present from that API version
					#if RHINO_VERSION_7_OR_NEWER
					if (RhinoMaterial.IsPhysicallyBased)
					{
						DiffuseColor = RhinoMaterial.PhysicallyBased.BaseColor.AsSystemColor();
						Roughness = (float)RhinoMaterial.PhysicallyBased.Roughness;
						Metallic = (float)RhinoMaterial.PhysicallyBased.Metallic;
						Alpha = (float)RhinoMaterial.PhysicallyBased.Opacity;
						IOR = (float)RhinoMaterial.PhysicallyBased.OpacityIOR;
					}
					#endif
				break;
				case "Picture":
					RhinoApp.WriteLine($"Warning. Picture Material ({RhinoMaterial.Name}) is partially supported.");
				break;
				case "Plaster":
					Metallic = 0;
					Roughness = 0;
				break;
				case "Plastic":
					Metallic = 0;
				break;
			}
			
			Texture[] MaterialTextures = RhinoMaterial.GetTextures();
			for (int TextureIndex = 0; TextureIndex < MaterialTextures.Length; ++TextureIndex)
			{
				Texture RhinoTexture = MaterialTextures[TextureIndex];
				if(RhinoTexture != null)
				{
					DatasmithTextureInfo TextureInfo = ExportContext.GetTextureInfoFromRhinoTexture(RhinoTexture.Id);
					if (TextureInfo != null)
					{
						AddTextureToMaterial(DSMaterial, TextureInfo, DiffuseColor);
					}
				}
			}

			if (EmissivePower > 0)
			{
				FDatasmithFacadeMaterialExpressionGeneric Multiply = DSMaterial.AddMaterialExpressionGeneric();
				Multiply.SetExpressionName("Multiply");
				Multiply.ConnectExpression(DSMaterial.GetEmissiveColor());
				
				var ColorEmission = DSMaterial.AddMaterialExpressionColor();
				ColorEmission.SetName("Emission Color");
				ColorEmission.SetsRGBColor(DiffuseColor.R, DiffuseColor.G, DiffuseColor.B, DiffuseColor.A);
				ColorEmission.ConnectExpression(Multiply.GetInput(0));
				
				FDatasmithFacadeMaterialExpressionScalar ColorIntensityScalar = DSMaterial.AddMaterialExpressionScalar();
				ColorIntensityScalar.SetName("Emission Power");
				ColorIntensityScalar.SetScalar(EmissivePower);
				ColorIntensityScalar.ConnectExpression(Multiply.GetInput(1));
				
				// the base color becomes white and we only use the emissive color
				DiffuseColor = Color.White;
			}
			
			// Set a diffuse color if there's nothing in the BaseColor
			if (DSMaterial.GetBaseColor().GetExpression() == null)
			{
				FDatasmithFacadeMaterialExpressionColor ColorExpression = DSMaterial.AddMaterialExpressionColor();
				ColorExpression.SetName("Diffuse Color");
				ColorExpression.SetsRGBColor(DiffuseColor.R, DiffuseColor.G, DiffuseColor.B, DiffuseColor.A);
				ColorExpression.ConnectExpression(DSMaterial.GetBaseColor());
			}

			if (Alpha < 1f)
			{
				DSMaterial.SetBlendMode(/*EBlendMode::BLEND_Translucent*/2);
				if (DSMaterial.GetOpacity().GetExpression() == null)
				{
					// Transparent color
					FDatasmithFacadeMaterialExpressionScalar Scalar = DSMaterial.AddMaterialExpressionScalar();
					Scalar.SetName("Opacity");
					Scalar.SetScalar(Alpha);
					Scalar.ConnectExpression(DSMaterial.GetOpacity());
				}
				else
				{
					// Modulate the opacity map with the color transparency setting
					FDatasmithFacadeMaterialExpressionGeneric Multiply = DSMaterial.AddMaterialExpressionGeneric();
					Multiply.SetExpressionName("Multiply");

					FDatasmithFacadeMaterialExpressionScalar Scalar = DSMaterial.AddMaterialExpressionScalar();
					Scalar.SetName("Opacity Output Level");
					Scalar.SetScalar(1 - (float)RhinoMaterial.Transparency);
					Scalar.ConnectExpression(Multiply.GetInput(0));

					FDatasmithFacadeMaterialExpression CurrentOpacityExpression = DSMaterial.GetOpacity().GetExpression();
					CurrentOpacityExpression.ConnectExpression(Multiply.GetInput(1));

					DSMaterial.GetOpacity().SetExpression(Multiply);
				}

				if (Math.Abs(IOR - 1) > 0.00001f)
				{
					// Note, currently there is no way to set the Refraction Mode in the Material
					// so while the ior might be properly set, refraction input is going to be disabled in the material
					FDatasmithFacadeMaterialExpressionScalar Refraction = DSMaterial.AddMaterialExpressionScalar();
					Refraction.SetName("Refraction");
					Refraction.SetScalar(IOR);
					Refraction.ConnectExpression(DSMaterial.GetRefraction());
				}
			}
			
			FDatasmithFacadeMaterialExpressionScalar ShininessExpression = DSMaterial.AddMaterialExpressionScalar();
			ShininessExpression.SetName("Roughness");
			ShininessExpression.SetScalar(Roughness);
			ShininessExpression.ConnectExpression(DSMaterial.GetRoughness());
			
			FDatasmithFacadeMaterialExpressionScalar ReflectivityExpression = DSMaterial.AddMaterialExpressionScalar();
			ReflectivityExpression.SetName("Metallic");
			ReflectivityExpression.SetScalar(Metallic);
			ReflectivityExpression.ConnectExpression(DSMaterial.GetMetallic());
		}

		private static void AddTextureToMaterial(FDatasmithFacadeUEPbrMaterial DSMaterial, DatasmithTextureInfo TextureInfo, Color DiffuseColor)
		{
			if (!TextureInfo.IsSupported())
			{
				return;
			}

			Texture RhinoTexture = TextureInfo.RhinoTexture;

			// Extract texture mapping info
			double BlendConstant, BlendA0, BlendA1, BlendA2, BlendA3;
			RhinoTexture.GetAlphaBlendValues(out BlendConstant, out BlendA0, out BlendA1, out BlendA2, out BlendA3);
			FDatasmithFacadeMaterialsUtils.FWeightedMaterialExpressionParameters WeightedExpressionParameters = new FDatasmithFacadeMaterialsUtils.FWeightedMaterialExpressionParameters((float)BlendConstant);
			FDatasmithFacadeMaterialsUtils.FUVEditParameters UVParameters = GetUVParameter(RhinoTexture);

			switch (RhinoTexture.TextureType)
			{
				case TextureType.Bitmap:
					{
						FDatasmithFacadeMaterialExpression TextureExpression = FDatasmithFacadeMaterialsUtils.CreateTextureExpression(DSMaterial, "Diffuse Map", TextureInfo.Name, UVParameters);

						WeightedExpressionParameters.SetColorsRGB(DiffuseColor.R, DiffuseColor.G, DiffuseColor.B, DiffuseColor.A);
						WeightedExpressionParameters.SetExpression(TextureExpression);
						FDatasmithFacadeMaterialExpression Expression = FDatasmithFacadeMaterialsUtils.CreateWeightedMaterialExpression(DSMaterial, "Diffuse Color", WeightedExpressionParameters);

						DSMaterial.GetBaseColor().SetExpression(Expression);
					}
					break;
				case TextureType.Bump:
					{
						FDatasmithFacadeMaterialExpression TextureExpression = FDatasmithFacadeMaterialsUtils.CreateTextureExpression(DSMaterial, "Bump Map", TextureInfo.Name, UVParameters);

						WeightedExpressionParameters.SetExpression(TextureExpression);
						WeightedExpressionParameters.SetTextureMode(FDatasmithFacadeTexture.ETextureMode.Bump);
						FDatasmithFacadeMaterialExpression Expression = FDatasmithFacadeMaterialsUtils.CreateWeightedMaterialExpression(DSMaterial, "Bump Height", WeightedExpressionParameters);

						DSMaterial.GetNormal().SetExpression(Expression);
					}
					break;
				case TextureType.Transparency:
					{
						FDatasmithFacadeMaterialExpression TextureExpression = FDatasmithFacadeMaterialsUtils.CreateTextureExpression(DSMaterial, "Opacity Map", TextureInfo.Name, UVParameters);

						Color BlendColor = Color.White;
						WeightedExpressionParameters.SetColorsRGB(BlendColor.R, BlendColor.G, BlendColor.B, BlendColor.A);
						WeightedExpressionParameters.SetExpression(TextureExpression);
						FDatasmithFacadeMaterialExpression Expression = FDatasmithFacadeMaterialsUtils.CreateWeightedMaterialExpression(DSMaterial, "White", WeightedExpressionParameters);

						DSMaterial.GetOpacity().SetExpression(Expression);
						if (Math.Abs(BlendConstant) > float.Epsilon)
						{
							DSMaterial.SetBlendMode(/*EBlendMode::BLEND_Translucent*/2);
						}
					}
					break;
			}

			
			// Sadly this can't be done in GetUVParameter() since the Expression is not exposed in FUVEditParameters
			// Replace this if FUVEditParameters.SetTilingPivot() is implemented in Datasmith Facade
			FDatasmithFacadeMaterialExpressionColor TilingPivotExpression = DatasmithRhinoUtilities.GetMaterialExpressionByName("Tiling_Pivot", DSMaterial) as FDatasmithFacadeMaterialExpressionColor;
			// Tiling Pivot for Textures need to be adjusted to (0, 1) so it matches Rhino Textures
			TilingPivotExpression?.SetColor(0, 1, 0, 1);
		}

		/// <summary>
		/// Returns the UV Parameters for the given Texture.
		/// If the texture uses a non-surface projection in Rhino, it'll be applied like if it was a surface projection instead
		/// since it's the way it's used in DataSmith and log a warning (warning only available from Version 8+)
		/// </summary>
		/// <param name="RhinoTexture"></param>
		/// <returns></returns>
		private static FDatasmithFacadeMaterialsUtils.FUVEditParameters GetUVParameter(Texture RhinoTexture)
		{
			// Extract texture mapping info
			FDatasmithFacadeMaterialsUtils.FUVEditParameters UVParameters = new FDatasmithFacadeMaterialsUtils.FUVEditParameters();

			// Use cached texture coordinates(channel 0)
			UVParameters.SetChannelIndex(0);

			float RepeatX;
			float RepeatY;
			float Degrees;
			float OffsetX;
			float OffsetY;

			// These two implementations are equivalent, however from Rhino8 and above, the API implemented
			// some new ways to gather UV transformation data that is said to be recommended and more precise
			// hence this separation so it supports a proper implementation in newer versions
			#if RHINO_VERSION_8_OR_NEWER
			{
				// this check is only available in 8+
				if(RhinoTexture.ProjectionMode != TextureProjectionModes.MappingChannel)
					RhinoApp.WriteLine($"Warning. Texture projection mode <{RhinoTexture.ProjectionMode}> is not supported in texture: <{RhinoTexture.FileName}>.");
				
				RhinoTexture.UvwTransform.DecomposeTextureMapping(out Vector3d Offset, out Vector3d Repeat, out Vector3d Rotation);
				RepeatX = (float)Repeat.X;
				RepeatY = (float)Repeat.Y;
				float RotationRadians = - (float) Rotation.Z; 
				Degrees = RotationRadians * (float)( 180.0f / Math.PI);
				float UserOffsetU = (float) - Offset.X;
				float UserOffsetV = (float) Offset.Y;

				float Cos = (float)Math.Cos(RotationRadians);
				float Sin = (float)Math.Sin(RotationRadians);
				OffsetX = Cos * UserOffsetU - Sin * UserOffsetV;
				OffsetY = Sin * UserOffsetU + Cos * UserOffsetV;
			}
			#else
			{
				float a = (float) RhinoTexture.UvwTransform[0, 0]; 
				float b = (float) RhinoTexture.UvwTransform[0, 1];
				float c = (float) RhinoTexture.UvwTransform[1, 0]; 
				float d = (float) RhinoTexture.UvwTransform[1, 1]; 
				float tx = (float) RhinoTexture.UvwTransform[0, 3];
				float ty = (float) RhinoTexture.UvwTransform[1, 3];
			
				RepeatX = (float) Math.Sqrt( (a * a) + (b * b));
				RepeatY = (float) Math.Sqrt( (c * c) + (d * d));
				float Radians =  (float) Math.Atan2(b, a);
				Degrees = (float) (Radians * 180 / Math.PI);

				OffsetX = tx / RepeatX;
				OffsetY = - ty / RepeatY;
			}
			#endif
			
			UVParameters.SetUVTiling(RepeatX, RepeatY);
			UVParameters.SetRotationAngle(Degrees);
			UVParameters.SetUVOffset(OffsetX, OffsetY);
			
			// Rotation Pivot for Textures need to be adjusted to (0, 1) so it matches Rhino Textures
			UVParameters.SetRotationPivot(0, 1, 0);
			
			return UVParameters;
		}
	}
}