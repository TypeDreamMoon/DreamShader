// Copyright (c) 2026 TypeDreamMoon. All rights reserved.
//
// See DreamShaderGeneratedAssetDigest.h for what the digest is for. This file is the policy: what
// counts as content, and therefore what counts as a hand edit.
//
// The governing principle is "the digest covers exactly what regeneration would destroy". A property
// regeneration never touches -- a preview mesh, a thumbnail angle, a physical material -- survives a
// rebuild untouched, so flagging it as divergence would refuse a rebuild in order to protect
// something that was never in danger. Conversely everything the rebuild resets or recreates is in,
// because that is precisely the set a user can lose without being asked.

#include "DreamShaderGeneratedAssetDigest.h"
// AppendInstanceSettingsDigestLines: a `.dsi` instance's keys.
#include "DreamShaderInstanceSettings.h"

#include "DreamShaderMaterialExpressionCompat.h"
#include "DreamShaderModule.h"
#include "DreamShaderVersionCompat.h"

#include "DreamPassPipeline.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstance.h"
#include "Misc/Crc.h"
#include "UObject/Package.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace UE::DreamShader::Editor::Private
{
	namespace
	{
		// Bumped whenever the text this file produces changes shape. Paired with the engine version
		// because the property set the reflection walk sees is the engine's, not ours: an engine
		// upgrade that adds one UPROPERTY to one expression class would otherwise re-fingerprint every
		// asset in the project at once and report the whole library as hand-edited.
		// DSD3: a generated ThinCustom instance's own parameter overrides left the digest (see
		// BuildMaterialInstanceDigestText). The text a DSD2 stamp was computed from listed every
		// override array, so comparing a DSD3 text against a DSD2 stamp would report every instance in
		// the project as hand-edited; bumping the tag retires the old stamps as Unstamped instead --
		// rebuilt normally, and restamped -- which is what the tag is for.
		// DSD4: an input is named by GetDreamShaderStableInputName. Break, Get and SetMaterialAttributes name their inputs
		// with translated text, so a DSD3 digest of a graph that has one depended on the language of the editor that
		// stamped it, and a team with editors in two languages saw each other's layers and blends as hand-edited.
		// An instance parameter's ExpressionGUID is left out without a new tag (ExportInstanceParameterValues): every DSD4
		// stamp was written with the GUID empty, and the text with it cleared is that text byte for byte.
		// DSD5: every name is digested in lower case -- an FName value, alone or inside an array or a struct, an input's
		// name, an object path. FName compares without case and a package keeps one spelling per name: a function output
		// generated as `result` beside something else spelled `Result` loads back as `Result`, so a DSD4 stamp read every
		// such asset as hand-edited the first time a new session compiled it again.
		// DSD6: a function call is read as what its caller owns (AppendFunctionCallInputs, MakeConnectionText). Its pins
		// are the callee's, and a DSD5 digest named them the way the engine does -- with the input's type while the node's
		// pointer into the callee is alive, without it once a rebuild of the callee had replaced that node -- and by index,
		// which a pin the callee gained moved. So a function that called another one read as hand-edited once its callee
		// had been rebuilt, and its next compile was refused (DSH8115). The tag moves for every asset, not only for those
		// that call a function: a ThinCustom instance's tag does not list the classes of its hidden base, which is digested
		// with it.
		constexpr const TCHAR* DigestFormatVersion = TEXT("DSD6");

		/** Whether a property's value holds an FName anywhere: itself, or an element, field, key or value of it. */
		bool DigestPropertyHoldsName(const FProperty* Property, const int32 Depth = 0)
		{
			if (!Property || Depth > 8)
			{
				return false;
			}
			if (Property->IsA<FNameProperty>())
			{
				return true;
			}
			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				return DigestPropertyHoldsName(ArrayProperty->Inner, Depth + 1);
			}
			if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
			{
				return DigestPropertyHoldsName(SetProperty->ElementProp, Depth + 1);
			}
			if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
			{
				return DigestPropertyHoldsName(MapProperty->KeyProp, Depth + 1) || DigestPropertyHoldsName(MapProperty->ValueProp, Depth + 1);
			}
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				for (TFieldIterator<FProperty> It(StructProperty->Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
				{
					if (DigestPropertyHoldsName(*It, Depth + 1))
					{
						return true;
					}
				}
			}
			return false;
		}

		// One override array as digest text, exported from a copy with every row's ExpressionGUID cleared. Regeneration
		// writes each override with an empty GUID (UMaterialInstance's setters invalidate it) and UE resolves it against
		// the parent's expression when the package next loads -- every override array, not only textures -- so the
		// instance read as hand-edited after its first reload, and the next compile and the cook refused it. The GUID is
		// the engine's link to the parent expression, not a value anyone sets; the name, value and every other field
		// still count. Exported the way the whole array always was: each row against the struct's defaults, so a
		// cleared GUID is left out exactly as an empty one was, and no stamp written before this needs retiring.
		FString ExportInstanceParameterValues(const FArrayProperty* ArrayProperty, const void* ValuePtr)
		{
			FString Value;
			const FStructProperty* Element = CastField<FStructProperty>(ArrayProperty->Inner);
			const FStructProperty* Guid = Element ? FindFProperty<FStructProperty>(Element->Struct, TEXT("ExpressionGUID")) : nullptr;
			if (!Guid || Guid->Struct != TBaseStructure<FGuid>::Get())
			{
				ArrayProperty->ExportTextItem_Direct(Value, ValuePtr, nullptr, nullptr, PPF_None);
				return Value;
			}

			void* Rows = ArrayProperty->AllocateAndInitializeValue();
			ArrayProperty->CopyCompleteValue(Rows, ValuePtr);
			FScriptArrayHelper Array(ArrayProperty, Rows);
			for (int32 Index = 0; Index < Array.Num(); ++Index)
			{
				Guid->ClearValue_InContainer(Array.GetRawPtr(Index));
			}
			ArrayProperty->ExportTextItem_Direct(Value, Rows, nullptr, nullptr, PPF_None);
			ArrayProperty->DestroyAndFreeValue(Rows);
			return Value;
		}

		// Node properties a user is free to change without meaning anything by it. Node coordinates are
		// the important entry: regeneration reassigns them from the Layout section anyway (they are
		// documented as not preserved), so a dragged node is not an edit to the material.
		//
		// NodeColor is here for a sharper reason, found by the clean-rebuild test rather than by
		// reading: a named reroute seeds its display colour from its own PATH NAME
		// (MaterialExpressions.cpp, CookDeterminism::MakeRandomColor). Regeneration deletes and
		// recreates the node, which lands on a new numeric suffix, which repaints it -- so leaving it
		// in made two rebuilds of one unchanged source disagree, and every material in the project
		// would have reported itself hand-edited the moment it was rebuilt.
		bool IsCosmeticDigestPropertyName(const FString& Name)
		{
			const FString NormalizedName = UE::DreamShader::NormalizeSettingKey(Name);
			return NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("NodeColor"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("MaterialExpressionEditorX"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("MaterialExpressionEditorY"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("bCommentBubbleVisible"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("bCollapsed"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("bHidePreviewWindow"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("bShowOutputNameOnPin"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("bRealtimePreview"))
				|| NormalizedName == UE::DreamShader::NormalizeSettingKey(TEXT("Desc"));
		}

		bool IsDigestSafeStructInner(const UScriptStruct* Struct, int32 Depth);

		bool IsDigestSafeProperty(const FProperty* Property, const int32 Depth)
		{
			if (!Property)
			{
				return false;
			}

			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				return IsDigestSafeStructInner(StructProperty->Struct, Depth + 1);
			}

			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				return IsDigestSafeProperty(ArrayProperty->Inner, Depth);
			}

			if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
			{
				return IsDigestSafeProperty(SetProperty->ElementProp, Depth);
			}

			if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
			{
				return IsDigestSafeProperty(MapProperty->KeyProp, Depth)
					&& IsDigestSafeProperty(MapProperty->ValueProp, Depth);
			}

			return true;
		}

		bool IsDigestSafeStructInner(const UScriptStruct* Struct, const int32 Depth)
		{
			if (!Struct)
			{
				return false;
			}

			// A struct nested this deep inside another is not something a material expression exposes
			// as a value; refusing it costs nothing and bounds the walk.
			if (Depth > 4)
			{
				return false;
			}

			const FName StructName = Struct->GetFName();
			// An expression input reaches the connected expression by pointer, and its exported text is
			// that object's path. Digesting it would make renaming or moving the package read as an
			// edit to every node in it. Connections are digested structurally instead, below.
			if (StructName == NAME_ExpressionInput
				|| Struct->GetName().Equals(TEXT("MaterialAttributesInput"), ESearchCase::IgnoreCase))
			{
				return false;
			}
			// Pin ids and named-reroute variable ids are deliberately carried across a regeneration
			// (that is what keeps call sites wired), so they are identity, not content.
			if (Struct == TBaseStructure<FGuid>::Get())
			{
				return false;
			}

			static TMap<const UScriptStruct*, bool> SafeStructCache;
			if (const bool* Cached = SafeStructCache.Find(Struct))
			{
				return *Cached;
			}

			// Seed the cache before recursing so a self-referential struct terminates.
			SafeStructCache.Add(Struct, true);

			bool bSafe = true;
			for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				if (!IsDigestSafeProperty(*It, Depth))
				{
					bSafe = false;
					break;
				}
			}

			SafeStructCache.Add(Struct, bSafe);
			return bSafe;
		}

		// One property's value as digest text, or false if the property does not contribute.
		bool TryBuildDigestPropertyValue(const UObject* Object, const FProperty* Property, FString& OutValue)
		{
			if (!Object || !IsDigestProperty(Property))
			{
				return false;
			}

			const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);
			if (!ValuePtr)
			{
				return false;
			}

			// FText exports with its namespace/key envelope, which is not stable enough to compare
			// across sessions; the display string is the part a user can actually edit.
			if (const FTextProperty* TextProperty = CastField<FTextProperty>(Property))
			{
				OutValue = TextProperty->GetPropertyValue(ValuePtr).ToString();
				return true;
			}

			// Object references digest as their path, so swapping a texture registers while the
			// pointer value (which differs every session) does not.
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
			{
				const UObject* Referenced = ObjectProperty->GetObjectPropertyValue(ValuePtr);
				// A path is names too (DSD5).
				OutValue = Referenced ? Referenced->GetPathName().ToLower() : TEXT("None");
				return true;
			}

			OutValue.Reset();
			Property->ExportTextItem_Direct(OutValue, ValuePtr, nullptr, nullptr, PPF_None);
			// The spelling of a name is whichever one its package kept (DSD5); only what it says counts. A value that holds
			// a name -- a Custom node's output list, say -- is compared without case as a whole.
			if (DigestPropertyHoldsName(Property))
			{
				OutValue.ToLowerInline();
			}
			return true;
		}

		void AppendObjectProperties(const UObject* Object, const TCHAR* LinePrefix, FString& InOutText)
		{
			if (!Object)
			{
				return;
			}

			// Sorted by name: the reflection iterator walks a class's own properties before its
			// super's, so relying on its order would make the digest depend on where in a hierarchy a
			// property happens to be declared.
			TArray<TPair<FString, FString>> Values;
			for (TFieldIterator<FProperty> It(Object->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				FString Value;
				if (TryBuildDigestPropertyValue(Object, *It, Value))
				{
					Values.Emplace(It->GetName(), MoveTemp(Value));
				}
			}

			Values.Sort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right)
			{
				return Left.Key < Right.Key;
			});

			for (const TPair<FString, FString>& Value : Values)
			{
				InOutText += FString::Printf(TEXT("%s %s=%s\n"), LinePrefix, *Value.Key, *Value.Value);
			}
		}

		FString MakeConnectionText(const FExpressionInput* Input, const TMap<UMaterialExpression*, int32>& IndexByExpression)
		{
			if (!Input || !Input->Expression)
			{
				return TEXT("-");
			}

			const int32* SourceIndex = IndexByExpression.Find(Input->Expression);
			// A function call's output by its name (DSD6): the callee decides the order of its outputs, and refreshing the
			// call from a callee that gained one renumbers everything that reads the call. Lower case, as every name is.
			FString Output = FString::FromInt(Input->OutputIndex);
			if (const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Input->Expression))
			{
				if (Call->FunctionOutputs.IsValidIndex(Input->OutputIndex))
				{
					Output = Call->FunctionOutputs[Input->OutputIndex].Output.OutputName.ToString().ToLower();
				}
			}
			return FString::Printf(
				TEXT("%d:%s:%d%d%d%d%d"),
				SourceIndex ? *SourceIndex : INDEX_NONE,
				*Output,
				Input->Mask,
				Input->MaskR,
				Input->MaskG,
				Input->MaskB,
				Input->MaskA);
		}

		/**
		 * A function call's inputs as what its caller owns (DSD6): the connected ones, each by the pin's own name, sorted.
		 *
		 * The pins are the callee's -- their names, types and order come from the function it calls -- and the node holds
		 * transient pointers to that function's FunctionInput nodes, which every rebuild of the callee replaces. The
		 * engine's GetInputName answers `Name (Type)` while such a pointer is alive and `Name` once a collection has cleared
		 * it, and a refresh from a callee that gained a pin moves every index after it; neither is an edit of the caller.
		 * An input the source left open is not listed, so a pin the callee added is not either, and wiring one by hand
		 * adds a line. A stable sort keeps two pins of one name in the callee's order.
		 */
		void AppendFunctionCallInputs(
			const UMaterialExpressionMaterialFunctionCall* Call,
			const TMap<UMaterialExpression*, int32>& IndexByExpression,
			FString& InOutText)
		{
			TArray<TPair<FString, FString>> Connected;
			for (const FFunctionExpressionInput& Input : Call->FunctionInputs)
			{
				if (Input.Input.Expression)
				{
					Connected.Emplace(Input.Input.InputName.ToString().ToLower(), MakeConnectionText(&Input.Input, IndexByExpression));
				}
			}
			Connected.StableSort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right)
			{
				return Left.Key.Compare(Right.Key, ESearchCase::CaseSensitive) < 0;
			});
			for (const TPair<FString, FString>& Input : Connected)
			{
				InOutText += FString::Printf(TEXT(" CALL IN %s=%s\n"), *Input.Key, *Input.Value);
			}
		}

		// The graph body, shared by materials and material functions: every node, its digest
		// properties, and every connection into it addressed by node index.
		void AppendExpressionGraph(
			TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions,
			const TMap<UMaterialExpression*, int32>& IndexByExpression,
			FString& InOutText)
		{
			for (int32 ExpressionIndex = 0; ExpressionIndex < Expressions.Num(); ++ExpressionIndex)
			{
				UMaterialExpression* Expression = Expressions[ExpressionIndex].Get();
				if (!Expression)
				{
					InOutText += FString::Printf(TEXT("NODE %d <null>\n"), ExpressionIndex);
					continue;
				}

				InOutText += FString::Printf(
					TEXT("NODE %d %s\n"),
					ExpressionIndex,
					*Expression->GetClass()->GetPathName());

				AppendObjectProperties(Expression, TEXT(" ARG"), InOutText);

				// Which attributes a GetMaterialAttributes publishes is an array of FGuid, left out above with every other
				// guid -- and the one place a guid is content: retargeting output 1 from BaseColor to Normal moves no
				// connection. By the attribute's own name. (A Set's list is in its input names below.)
				if (const UMaterialExpressionGetMaterialAttributes* Get = Cast<UMaterialExpressionGetMaterialAttributes>(Expression))
				{
					FString AttributeNames;
					for (const FGuid& AttributeId : Get->AttributeGetTypes)
					{
						AttributeNames += FMaterialAttributeDefinitionMap::GetAttributeName(AttributeId);
						AttributeNames += TEXT(",");
					}
					InOutText += FString::Printf(TEXT(" ARG AttributeGetTypes=%s\n"), *AttributeNames);
				}

				if (const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
				{
					AppendFunctionCallInputs(Call, IndexByExpression, InOutText);
					continue;
				}

				const int32 InputCount = GetDreamShaderExpressionInputCount(Expression);
				for (int32 InputIndex = 0; InputIndex < InputCount; ++InputIndex)
				{
					const FExpressionInput* Input = Expression->GetInput(InputIndex);
					const FName InputName = GetDreamShaderStableInputName(Expression, InputIndex);
					InOutText += FString::Printf(
						TEXT(" IN %d %s=%s\n"),
						InputIndex,
						InputName.IsNone() ? TEXT("-") : *InputName.ToString().ToLower(),
						*MakeConnectionText(Input, IndexByExpression));
				}
			}
		}

		TMap<UMaterialExpression*, int32> BuildExpressionIndex(TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions)
		{
			TMap<UMaterialExpression*, int32> IndexByExpression;
			IndexByExpression.Reserve(Expressions.Num());
			for (int32 ExpressionIndex = 0; ExpressionIndex < Expressions.Num(); ++ExpressionIndex)
			{
				if (UMaterialExpression* Expression = Expressions[ExpressionIndex].Get())
				{
					IndexByExpression.Add(Expression, ExpressionIndex);
				}
			}
			return IndexByExpression;
		}

		// The material render state DreamShader owns. Read as typed fields rather than by name so that
		// this list and ResetMaterialToDefaults (DreamShaderMaterialGeneratorSupport.cpp), which is the
		// set of properties a rebuild restores, cannot drift apart without a compile error. Everything
		// absent here is untouched by a rebuild and therefore not a hand edit worth blocking on.
		void AppendMaterialSettings(UMaterial* Material, FString& InOutText)
		{
			InOutText += FString::Printf(TEXT("SET BlendMode=%d\n"), static_cast<int32>(Material->BlendMode.GetValue()));
			InOutText += FString::Printf(TEXT("SET MaterialDomain=%d\n"), static_cast<int32>(Material->MaterialDomain.GetValue()));
			InOutText += FString::Printf(TEXT("SET ShadingModels=%u\n"), Material->GetShadingModels().GetShadingModelField());
			InOutText += FString::Printf(TEXT("SET TwoSided=%d\n"), Material->TwoSided ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET OpacityMaskClipValue=%s\n"), *FString::SanitizeFloat(Material->OpacityMaskClipValue));
			InOutText += FString::Printf(TEXT("SET Wireframe=%d\n"), Material->Wireframe ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET DitheredLODTransition=%d\n"), Material->DitheredLODTransition ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET DitherOpacityMask=%d\n"), Material->DitherOpacityMask ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bAllowNegativeEmissiveColor=%d\n"), Material->bAllowNegativeEmissiveColor ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bCastDynamicShadowAsMasked=%d\n"), Material->bCastDynamicShadowAsMasked ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bCastRayTracedShadows=%d\n"), Material->bCastRayTracedShadows ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bEnableResponsiveAA=%d\n"), Material->bEnableResponsiveAA ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bScreenSpaceReflections=%d\n"), Material->bScreenSpaceReflections ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bContactShadows=%d\n"), Material->bContactShadows ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bDisableDepthTest=%d\n"), Material->bDisableDepthTest ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bOutputTranslucentVelocity=%d\n"), Material->bOutputTranslucentVelocity ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bWriteOnlyAlpha=%d\n"), Material->bWriteOnlyAlpha ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET BlendableOutputAlpha=%d\n"), Material->BlendableOutputAlpha ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET TranslucencyLightingMode=%d\n"), static_cast<int32>(Material->TranslucencyLightingMode.GetValue()));
			InOutText += FString::Printf(TEXT("SET bTangentSpaceNormal=%d\n"), Material->bTangentSpaceNormal ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bAlwaysEvaluateWorldPositionOffset=%d\n"), Material->bAlwaysEvaluateWorldPositionOffset ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bFullyRough=%d\n"), Material->bFullyRough ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bIsSky=%d\n"), Material->bIsSky ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET bIsThinSurface=%d\n"), Material->bIsThinSurface ? 1 : 0);
			InOutText += FString::Printf(TEXT("SET MaterialDecalResponse=%d\n"), static_cast<int32>(Material->MaterialDecalResponse.GetValue()));
#if DREAMSHADER_UE_VERSION_AT_LEAST(5, 4)
			InOutText += FString::Printf(TEXT("SET bHasPixelAnimation=%d\n"), Material->bHasPixelAnimation ? 1 : 0);
#endif
			InOutText += FString::Printf(TEXT("SET NumCustomizedUVs=%d\n"), Material->NumCustomizedUVs);
		}
	}

	bool IsDigestSafeStruct(const UScriptStruct* Struct)
	{
		return IsDigestSafeStructInner(Struct, 0);
	}

	bool IsDigestProperty(const FProperty* Property)
	{
		if (!Property
			|| Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_Transient | CPF_DuplicateTransient)
			|| !Property->HasAnyPropertyFlags(CPF_Edit)
			|| IsMaterialExpressionInputProperty(Property)
			|| IsCosmeticDigestPropertyName(Property->GetName()))
		{
			return false;
		}

		return IsDigestSafeProperty(Property, 0);
	}

	namespace
	{
		// The reflected layout of one expression class as the digest sees it: every property the
		// digest would walk, by name and C++ type, sorted. The value is what makes two stamps
		// comparable, so it belongs in the schema tag rather than in the digest itself.
		void AppendClassLayout(const UClass* Class, FString& InOutText)
		{
			TArray<FString> Lines;
			for (TFieldIterator<FProperty> It(Class, EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				if (IsDigestProperty(*It))
				{
					Lines.Add(FString::Printf(TEXT("%s:%s"), *It->GetName(), *It->GetCPPType()));
				}
			}
			Lines.Sort();
			InOutText += Class->GetPathName();
			InOutText += TEXT("{");
			InOutText += FString::Join(Lines, TEXT(","));
			InOutText += TEXT("}\n");
		}

		// Whether a property is part of a pass pipeline's content: what BuildPassPipelineDigestText writes, and so what the
		// layout of a pipeline type lists. The two source stamps are the compiler's bookkeeping, not content.
		bool IsPassPipelineDigestProperty(const FProperty* Property)
		{
			if (!Property || Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
			{
				return false;
			}
			const FName Name = Property->GetFName();
			return Name != GET_MEMBER_NAME_CHECKED(UDreamPassPipeline, SourceFilePath)
				&& Name != GET_MEMBER_NAME_CHECKED(UDreamPassPipeline, SourceHash);
		}

		// The layout of the pipeline class or of one of its structs: every content property, depth unbounded -- the whole
		// value of each goes into the digest as exported text, so a field added anywhere below it changes that text.
		void AppendPassPipelineLayout(const UStruct* Struct, FString& InOutText)
		{
			TArray<FString> Lines;
			for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				if (IsPassPipelineDigestProperty(*It))
				{
					Lines.Add(FString::Printf(TEXT("%s:%s"), *It->GetName(), *It->GetCPPType()));
				}
			}
			Lines.Sort();
			InOutText += Struct->GetPathName();
			InOutText += TEXT("{");
			InOutText += FString::Join(Lines, TEXT(","));
			InOutText += TEXT("}\n");
		}

		// Every struct a pass pipeline's content reaches, by path, each once.
		void CollectPassPipelineStructPathNames(const FProperty* Property, TArray<FString>& InOutPathNames);

		void CollectPassPipelineStructPathNames(const UStruct* Struct, TArray<FString>& InOutPathNames)
		{
			for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				if (IsPassPipelineDigestProperty(*It))
				{
					CollectPassPipelineStructPathNames(*It, InOutPathNames);
				}
			}
		}

		void CollectPassPipelineStructPathNames(const FProperty* Property, TArray<FString>& InOutPathNames)
		{
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				const FString PathName = StructProperty->Struct->GetPathName();
				if (!InOutPathNames.Contains(PathName))
				{
					InOutPathNames.Add(PathName);
					CollectPassPipelineStructPathNames(StructProperty->Struct, InOutPathNames);
				}
			}
			else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				CollectPassPipelineStructPathNames(ArrayProperty->Inner, InOutPathNames);
			}
			else if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
			{
				CollectPassPipelineStructPathNames(SetProperty->ElementProp, InOutPathNames);
			}
			else if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
			{
				CollectPassPipelineStructPathNames(MapProperty->KeyProp, InOutPathNames);
				CollectPassPipelineStructPathNames(MapProperty->ValueProp, InOutPathNames);
			}
		}

		// The layout text of a list of classes named by path, in the order given. A name that no longer
		// resolves to a class is written as such rather than skipped: a class the engine dropped is a
		// schema change too, and the tag must move for it. A pass pipeline's list names its class and
		// the structs its content reaches, which are laid out in full (AppendPassPipelineLayout).
		FString BuildClassLayoutTextForNames(const TArray<FString>& ClassPathNames)
		{
			FString Text;
			for (const FString& ClassPathName : ClassPathNames)
			{
				if (const UClass* Class = FindObject<UClass>(nullptr, *ClassPathName))
				{
					if (Class->IsChildOf(UDreamPassPipeline::StaticClass()))
					{
						AppendPassPipelineLayout(Class, Text);
					}
					else
					{
						AppendClassLayout(Class, Text);
					}
				}
				else if (const UScriptStruct* Struct = FindObject<UScriptStruct>(nullptr, *ClassPathName))
				{
					AppendPassPipelineLayout(Struct, Text);
				}
				else
				{
					Text += ClassPathName;
					Text += TEXT("{missing}\n");
				}
			}
			return Text;
		}
	}

	TArray<FString> CollectDigestClassPathNames(UObject* Asset)
	{
		// Every expression class in the graph, once each, in path order so the list is stable across
		// sessions. Compared case-sensitively for the same reason the define tables are: FString's
		// own ordering is not, and an order that can flip between runs is a tag that can flip.
		TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions;
		if (UMaterial* Material = Cast<UMaterial>(Asset))
		{
			Expressions = Material->GetExpressions();
		}
		else if (UMaterialFunction* MaterialFunction = Cast<UMaterialFunction>(Asset))
		{
			Expressions = MaterialFunction->GetExpressions();
		}
		TArray<FString> ClassPathNames;
		if (const UDreamPassPipeline* Pipeline = Cast<UDreamPassPipeline>(Asset))
		{
			// No graph: the types the content is made of. A plugin update that adds a field to a pass struct retires the
			// stamps as Unstamped instead of reporting every pipeline as hand-edited.
			ClassPathNames.Add(Pipeline->GetClass()->GetPathName());
			CollectPassPipelineStructPathNames(Pipeline->GetClass(), ClassPathNames);
		}
		for (const TObjectPtr<UMaterialExpression>& Expression : Expressions)
		{
			if (Expression)
			{
				ClassPathNames.AddUnique(Expression->GetClass()->GetPathName());
			}
		}
		ClassPathNames.Sort([](const FString& Left, const FString& Right)
		{
			return Left.Compare(Right, ESearchCase::CaseSensitive) < 0;
		});
		return ClassPathNames;
	}

	FString MakeDigestSchemaTagForClasses(const TArray<FString>& ClassPathNames)
	{
		// Format version, engine version, and a fingerprint of the reflected layout of the expression
		// classes named. The last part is what an engine version cannot cover: a source build of the
		// engine can add or rename a UPROPERTY on an expression class between two sessions without
		// the version moving, and the digest walks exactly those properties -- so the stamp written
		// before the change would read as a hand edit on every asset that uses the class (a MoonToon
		// material whose fork-side expression classes gained pins was refused a rebuild that way).
		// Folding the layout into the schema turns that into "Unstamped" instead: rebuilt normally,
		// and restamped.
		//
		// WHICH classes is the subtle half, and it is why the list is a parameter. At stamp time it is
		// the classes the generator just placed. At check time it must be that SAME list -- read back
		// from the stamp -- and not whatever the asset holds now: a node added by hand is usually a
		// class the graph did not have, and fingerprinting the current graph would then move the tag,
		// read as "schema changed", and wave the one edit the gate exists to catch straight through
		// as Unstamped. Found by DreamShader.Compiler.Divergence.HandEditsAreDetected.
		return FString::Printf(
			TEXT("%s-%d.%d-%08x"),
			DigestFormatVersion,
			DREAMSHADER_UE_MAJOR,
			DREAMSHADER_UE_MINOR,
			FCrc::StrCrc32(*BuildClassLayoutTextForNames(ClassPathNames)));
	}

	FString MakeDigestSchemaTag(UObject* Asset)
	{
		return MakeDigestSchemaTagForClasses(CollectDigestClassPathNames(Asset));
	}

	FString BuildMaterialDigestText(UMaterial* Material)
	{
		if (!Material)
		{
			return FString();
		}

		FString Text = TEXT("KIND Material\n");
		AppendMaterialSettings(Material, Text);

		TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions = Material->GetExpressions();
		const TMap<UMaterialExpression*, int32> IndexByExpression = BuildExpressionIndex(Expressions);
		Text += FString::Printf(TEXT("NODES %d\n"), Expressions.Num());
		AppendExpressionGraph(Expressions, IndexByExpression, Text);

		// The material property inputs the Outputs block wires. Nulled and rebuilt on every
		// regeneration, so a rewired output is squarely a hand edit.
		for (int32 MaterialPropertyIndex = 0; MaterialPropertyIndex < MP_MAX; ++MaterialPropertyIndex)
		{
			const FExpressionInput* Input =
				Material->GetExpressionInputForProperty(static_cast<EMaterialProperty>(MaterialPropertyIndex));
			if (!Input || !Input->Expression)
			{
				continue;
			}

			Text += FString::Printf(
				TEXT("OUT %d=%s\n"),
				MaterialPropertyIndex,
				*MakeConnectionText(Input, IndexByExpression));
		}

		return Text;
	}

	FString BuildMaterialFunctionDigestText(UMaterialFunction* MaterialFunction)
	{
		if (!MaterialFunction)
		{
			return FString();
		}

		// The asset-level fields regeneration reapplies from the source block's settings; anything
		// absent from the source is cleared, so all four are destroyable state.
		FString Text = TEXT("KIND MaterialFunction\n");
		Text += FString::Printf(TEXT("FN Usage=%d\n"), static_cast<int32>(MaterialFunction->GetMaterialFunctionUsage()));
		Text += FString::Printf(TEXT("FN Description=%s\n"), *MaterialFunction->Description);
		Text += FString::Printf(TEXT("FN ExposeToLibrary=%d\n"), MaterialFunction->bExposeToLibrary ? 1 : 0);
		Text += FString::Printf(TEXT("FN UserExposedCaption=%s\n"), *MaterialFunction->GetUserExposedCaption());
		for (const FText& Category : MaterialFunction->LibraryCategoriesText)
		{
			Text += FString::Printf(TEXT("FN Category=%s\n"), *Category.ToString());
		}

		TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions = MaterialFunction->GetExpressions();
		const TMap<UMaterialExpression*, int32> IndexByExpression = BuildExpressionIndex(Expressions);
		Text += FString::Printf(TEXT("NODES %d\n"), Expressions.Num());
		AppendExpressionGraph(Expressions, IndexByExpression, Text);

		return Text;
	}

	FString BuildMaterialInstanceDigestText(UMaterialInstance* Instance)
	{
		if (!Instance)
		{
			return FString();
		}

		FString Text = TEXT("KIND MaterialInstance\n");
		Text += FString::Printf(TEXT("MI Parent=%s\n"), Instance->Parent ? *Instance->Parent->GetPathName() : TEXT("None"));

		// The one exclusion that is not about cosmetics: on the ThinCustom pair the instance's own
		// parameter overrides are NOT content, they are the user tuning the thing the instance exists
		// to let them tune. Folding them in made dragging a slider in the instance panel read as a hand
		// edit and permanently refuse the .dsm's rebuild -- the plugin's most ordinary usage judged a
		// violation. They are covered instead by the Tweaked state (which does not block) and by
		// capture-and-restore across the rebuild (DreamShaderThinCustomParameterOverrides.h), so
		// nothing about them is silently lost by leaving them out here.
		//
		// The exclusion is scoped to the pair rather than to material instances at large: any OTHER
		// generated instance shape has no rebuild that puts its overrides back, so for those the
		// overrides stay exactly what they were -- destroyable content.
		if (!IsThinCustomInstancePair(Instance))
		{
			// Every override array in one reflection sweep rather than a hand-written list: the set grows
			// between engine versions (texture collections, sparse volume textures), and a missed array
			// would be a parameter a user can tune and silently lose. Regeneration calls
			// ClearParameterValuesEditorOnly and reapplies the source's overrides, so on a freshly generated instance these
			// hold exactly what the source wrote -- anything more is somebody's hand edit.
			TArray<TPair<FString, FString>> ParameterValues;
			for (TFieldIterator<FProperty> It(Instance->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				FProperty* Property = *It;
				if (!Property
					|| !CastField<FArrayProperty>(Property)
					|| !Property->GetName().EndsWith(TEXT("ParameterValues"), ESearchCase::CaseSensitive))
				{
					continue;
				}

				const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Instance);
				if (!ValuePtr)
				{
					continue;
				}

				// Rows name their parameters and reference their textures: compared without case (DSD5).
				FString Value = ExportInstanceParameterValues(CastFieldChecked<FArrayProperty>(Property), ValuePtr).ToLower();
				ParameterValues.Emplace(Property->GetName(), MoveTemp(Value));
			}

			ParameterValues.Sort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right)
			{
				return Left.Key < Right.Key;
			});
			for (const TPair<FString, FString>& Value : ParameterValues)
			{
				Text += FString::Printf(TEXT("MI %s=%s\n"), *Value.Key, *Value.Value);
			}

			const FStaticParameterSet& StaticParameters = Instance->GetStaticParameters();
			for (const FStaticSwitchParameter& Switch : StaticParameters.StaticSwitchParameters)
			{
				Text += FString::Printf(
					TEXT("MI Switch %s=%d/%d\n"),
					*Switch.ParameterInfo.Name.ToString().ToLower(),
					Switch.Value ? 1 : 0,
					Switch.bOverride ? 1 : 0);
			}
			for (const FStaticComponentMaskParameter& Mask : StaticParameters.EditorOnly.StaticComponentMaskParameters)
			{
				Text += FString::Printf(
					TEXT("MI Mask %s=%d%d%d%d/%d\n"),
					*Mask.ParameterInfo.Name.ToString().ToLower(),
					Mask.R ? 1 : 0,
					Mask.G ? 1 : 0,
					Mask.B ? 1 : 0,
					Mask.A ? 1 : 0,
					Mask.bOverride ? 1 : 0);
			}

			// A `.dsi` instance's keys: BasePropertyOverrides and the key table are
			// content a rebuild resets, so a hand edit of them has to read as Diverged. In this branch only, so the
			// ThinCustom pair's digest -- and with it the format tag -- is unchanged.
			::UE::DreamShader::Editor::Compiler::AppendInstanceSettingsDigestLines(Instance, Text);
		}

		// The ThinCustom pair is one unit: the graph lives on the hidden base, so an edit made there
		// has to register against the instance, which is the asset the ownership metadata sits on.
		// This half is what still makes a graph edit -- the thing a rebuild really would destroy --
		// divergence on a ThinCustom material.
		//
		// Deliberately a NARROWER test than IsThinCustomInstancePair: it covers the saved pair, whose
		// base is a subobject in the instance's own package. A memory-only base lives in the transient
		// package and is not digested, which is unchanged from before and is the one shape of hidden
		// base nobody can open to edit in the first place.
		if (UMaterial* BaseMaterial = Cast<UMaterial>(Instance->Parent))
		{
			if (BaseMaterial->GetOutermost() == Instance->GetOutermost())
			{
				Text += TEXT("BASE\n");
				Text += BuildMaterialDigestText(BaseMaterial);
			}
		}

		return Text;
	}

	FString BuildPassPipelineDigestText(UDreamPassPipeline* Pipeline)
	{
		if (!Pipeline)
		{
			return FString();
		}

		// Each property whole, as its exported text: nested structs and the object paths of materials, textures and the
		// export targets included. Sorted by name, as the expression walk sorts. The source stamps stay out: they are the
		// compiler's, and the source hash moves with every edit of the `.dsp`.
		TArray<TPair<FString, FString>> Values;
		for (TFieldIterator<FProperty> It(Pipeline->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (!IsPassPipelineDigestProperty(*It))
			{
				continue;
			}
			FString Value;
			It->ExportTextItem_Direct(Value, It->ContainerPtrToValuePtr<void>(Pipeline), nullptr, nullptr, PPF_None);
			Values.Emplace(It->GetName(), MoveTemp(Value));
		}
		Values.Sort([](const TPair<FString, FString>& Left, const TPair<FString, FString>& Right)
		{
			return Left.Key.Compare(Right.Key, ESearchCase::CaseSensitive) < 0;
		});

		FString Text = TEXT("KIND PassPipeline\n");
		for (const TPair<FString, FString>& Value : Values)
		{
			Text += FString::Printf(TEXT("PROP %s=%s\n"), *Value.Key, *Value.Value);
		}
		return Text;
	}

	FString BuildOutputDigestText(UObject* Asset)
	{
		// Instance first: UDreamShaderMaterialInstance is a UMaterialInstance, never a UMaterial, but
		// checking in the other order would be a live trap for whoever adds the next asset class.
		if (UMaterialInstance* Instance = Cast<UMaterialInstance>(Asset))
		{
			return BuildMaterialInstanceDigestText(Instance);
		}
		if (UMaterial* Material = Cast<UMaterial>(Asset))
		{
			return BuildMaterialDigestText(Material);
		}
		if (UMaterialFunction* MaterialFunction = Cast<UMaterialFunction>(Asset))
		{
			return BuildMaterialFunctionDigestText(MaterialFunction);
		}
		if (UDreamPassPipeline* Pipeline = Cast<UDreamPassPipeline>(Asset))
		{
			return BuildPassPipelineDigestText(Pipeline);
		}
		return FString();
	}

	FString BuildOutputDigest(UObject* Asset, const FString& SchemaTag)
	{
		const FString DigestText = BuildOutputDigestText(Asset);
		if (DigestText.IsEmpty())
		{
			return FString();
		}

		return FString::Printf(TEXT("%s:%08x"), *SchemaTag, FCrc::StrCrc32(*DigestText));
	}

	FString BuildOutputDigest(UObject* Asset)
	{
		return BuildOutputDigest(Asset, MakeDigestSchemaTag(Asset));
	}

	bool IsThinCustomInstancePair(const UMaterialInstance* Instance)
	{
		if (!Instance)
		{
			return false;
		}

		const UMaterial* BaseMaterial = Cast<UMaterial>(Instance->Parent);
		if (!BaseMaterial)
		{
			return false;
		}

		// The pair is hosted two different ways, and a same-package test alone sees only one of them:
		//
		//   persisted -- the base is a hidden SUBOBJECT of the instance, so the two share one package;
		//   in memory -- the base lives in the TRANSIENT package while the instance keeps its own
		//     /Game package (PKG_NewlyCreated), so their outermosts differ.
		//
		// The second is the editor's default mode, which is where a designer actually tunes a slider,
		// so a test that missed it would leave the whole point of the Tweaked state unimplemented
		// exactly where it matters most. See EnsureThinCustomBaseMaterial.
		return BaseMaterial->GetOuter() == Instance
			|| BaseMaterial->GetOutermost() == Instance->GetOutermost()
			|| BaseMaterial->GetOutermost() == GetTransientPackage();
	}

	bool GeneratedInstanceHasParameterOverrides(UObject* Asset)
	{
		UMaterialInstance* Instance = Cast<UMaterialInstance>(Asset);
		if (!Instance || !IsThinCustomInstancePair(Instance))
		{
			return false;
		}

		// The same reflection sweep the digest used to do, for the same reason: the set of override
		// arrays grows between engine versions, and a hand-written list would go quietly out of date.
		for (TFieldIterator<FProperty> It(Instance->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(*It);
			if (!ArrayProperty || !ArrayProperty->GetName().EndsWith(TEXT("ParameterValues"), ESearchCase::CaseSensitive))
			{
				continue;
			}

			FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Instance));
			if (ArrayHelper.Num() > 0)
			{
				return true;
			}
		}

		const FStaticParameterSet& StaticParameters = Instance->GetStaticParameters();
		return StaticParameters.StaticSwitchParameters.Num() > 0
			|| StaticParameters.EditorOnly.StaticComponentMaskParameters.Num() > 0;
	}
}
