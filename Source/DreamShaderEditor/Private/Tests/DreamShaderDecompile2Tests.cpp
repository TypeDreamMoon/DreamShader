// Copyright (c) 2026 TypeDreamMoon. All rights reserved.
//
// DreamShader.Compiler2.Decompile.* -- the 2.0 decompiler through the editor's one seam onto it
// (Tools/DreamShaderDecompileTools.h -> the decompile service -> GetIRDecompiler / the instance decompiler).
//
// The round trip proper -- source, assets, text, the same assets again -- is data (Tests/Corpus/Roundtrip, run by
// DreamShader.Compiler2.Roundtrip.Corpus). What is here is what a corpus cannot say: which request gets which answer.
// A ThinCustom pair read through its hidden base, `/// @name` written only when asked and only when needed, a plain
// instance answered with a `.dsi`, and the refusals with their codes.

#include "DreamShaderTestCorpusLayers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Decompiler/DreamShaderDecompileService.h"
#include "Tools/DreamShaderDecompileTools.h"

#include "DreamShaderBuiltinCatalog.h"
#include "DreamShaderVersionCompat.h"
#include "Engine/Texture2D.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialExpressionStaticBool.h"
#include "Materials/MaterialExpressionStaticSwitch.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialInstanceConstant.h"
#include "RenderUtils.h"

#if DREAMSHADER_WITH_SUBSTRATE_BUILTINS
#include "Materials/MaterialExpressionSubstrate.h"
#endif

// Nodes an engine may not have: without them there is nothing of the kind to decompile.
#if __has_include("Materials/MaterialExpressionConvert.h")
#include "Materials/MaterialExpressionConvert.h"
#define DREAMSHADER_DECOMPILE2_TESTS_WITH_CONVERT 1
#else
#define DREAMSHADER_DECOMPILE2_TESTS_WITH_CONVERT 0
#endif
#if __has_include("Materials/MaterialExpressionSwitch.h")
#include "Materials/MaterialExpressionSwitch.h"
#define DREAMSHADER_DECOMPILE2_TESTS_WITH_SWITCH 1
#else
#define DREAMSHADER_DECOMPILE2_TESTS_WITH_SWITCH 0
#endif

// This file's own namespace: the module builds as a unity blob.
namespace UE::DreamShader::Editor::Private::Decompile2Tests
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	using FRequest = ::UE::DreamShader::Editor::FDreamShaderDecompileRequest;
	using FResult = ::UE::DreamShader::Editor::FDreamShaderDecompileResult;
	using EFormat = ::UE::DreamShader::Editor::EDreamShaderDecompileFormat;

	inline bool HasCode(const FResult& Result, const TCHAR* Code)
	{
		return Result.Diagnostics.ContainsByPredicate([Code](const UE::DreamShader::Lang::FLangDiagnostic& Diagnostic)
		{
			return Diagnostic.Code.Equals(Code, ESearchCase::CaseSensitive);
		});
	}

	inline FString Describe(const FResult& Result)
	{
		TArray<FString> Lines;
		for (const UE::DreamShader::Lang::FLangDiagnostic& Diagnostic : Result.Diagnostics)
		{
			Lines.Add(UE::DreamShader::Lang::FLangDiagnosticSink::ToWireString(Diagnostic));
		}
		return Result.Error + TEXT(" | ") + FString::Join(Lines, TEXT(" | "));
	}

	/** Writes and compiles Source into the fixture, and hands back the asset named AssetName. */
	inline UObject* CompileAndLoad(FAutomationTestBase& Test, FDreamShaderCompile2Fixture& Fixture, const FString& Source, const TCHAR* AssetName)
	{
		Test.AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("package was marked as deleted in editor, but has been modified on disk"), EAutomationExpectedErrorFlags::Contains, -1);

		if (!Fixture.WriteSource(Test, Source))
		{
			return nullptr;
		}
		UE::DreamShader::FDreamShaderError Error;
		if (!CompileDreamShaderTestAssets(Fixture.GetSourceFilePath(), Error, /*bForce*/ true, /*bEphemeralThinCustom*/ false))
		{
			ExpectDreamShaderTestCompile(Test, TEXT("the decompile fixture compiles"), false, Error);
			return nullptr;
		}
		const FString ObjectPath = Fixture.MakeObjectPath(AssetName);
		Fixture.TrackObjectPath(ObjectPath);
		UObject* Asset = LoadObject<UObject>(nullptr, *ObjectPath);
		if (!Asset)
		{
			Test.AddError(FString::Printf(TEXT("the compile did not make '%s'."), *ObjectPath));
		}
		return Asset;
	}

	/** The text parses as 2.0 source of the kind its file name says. */
	inline bool ParsesAs(FAutomationTestBase& Test, const FString& FileName, const FString& Text)
	{
		using namespace UE::DreamShader::Lang;
		const FLangParseResult Parsed = ParseDreamShaderLang(FLangSourceText(FileName, Text), FLangParseOptions());
		const TArray<FString> Errors = GatherDreamShaderLangDiagnostics(Parsed.Diagnostics, ELangSeverity::Error);
		Test.TestTrue(FString::Printf(TEXT("the text parses as '%s' (%s)\n%s"), *FileName, *FString::Join(Errors, TEXT(" | ")), *Text), Parsed.Succeeded());
		return Parsed.Succeeded();
	}

	static const TCHAR* const GMaterialSource = TEXT(
		"#pragma material(ShadingModel = Unlit, BlendMode = Opaque)\n"
		"\n"
		"/// @group Look @desc The tint\n"
		"uniform float3 Tint = float3(1, 0.5, 0.25);\n"
		"/// @slider 0 4\n"
		"uniform float Gain = 0.5;\n"
		"\n"
		"export void {NAME}(inout material m)\n"
		"{\n"
		"    #pragma region Maths\n"
		"    float3 Scaled = Tint * Gain;\n"
		"    #pragma endregion\n"
		"    m.EmissiveColor = Scaled;\n"
		"}\n");

	/** FString::Printf takes a literal format only, so the fixture's one hole is filled by name. */
	inline FString MakeMaterialSource(const TCHAR* EntryName)
	{
		return FString(GMaterialSource).Replace(TEXT("{NAME}"), EntryName, ESearchCase::CaseSensitive);
	}

	/** Every needle in the text, each one said on its own. */
	inline void ExpectSnippets(FAutomationTestBase& Test, const TCHAR* What, const FString& Text, std::initializer_list<const TCHAR*> Needles)
	{
		for (const TCHAR* Needle : Needles)
		{
			Test.TestTrue(FString::Printf(TEXT("%s: '%s'\n%s"), What, Needle, *Text), Text.Contains(Needle, ESearchCase::CaseSensitive));
		}
	}

	/** A node of an engine class by its script path: this module does not link Landscape. */
	inline UMaterialExpression* CreateExpressionByPath(UMaterial* Material, const TCHAR* ClassPath)
	{
		UClass* Class = FindObject<UClass>(nullptr, ClassPath);
		return Class ? UMaterialEditingLibrary::CreateMaterialExpression(Material, Class) : nullptr;
	}

	/** A property set as the details panel would paste it. */
	inline bool ImportPropertyText(UObject* Object, const TCHAR* PropertyName, const TCHAR* Text)
	{
		const FProperty* Property = Object ? Object->GetClass()->FindPropertyByName(PropertyName) : nullptr;
		return Property && Property->ImportText_InContainer(Text, Object, Object, PPF_None) != nullptr;
	}

	/** The first node of the class named ClassName in the material Asset is, or builds on. */
	inline UMaterialExpression* FindExpressionOfClass(UObject* Asset, const TCHAR* ClassName)
	{
		UMaterialInterface* Interface = Cast<UMaterialInterface>(Asset);
		UMaterial* Material = Interface ? Interface->GetMaterial() : nullptr;
		if (!Material)
		{
			return nullptr;
		}
		for (UMaterialExpression* Expression : Material->GetExpressions())
		{
			if (Expression && Expression->GetClass()->GetName().Equals(ClassName, ESearchCase::CaseSensitive))
			{
				return Expression;
			}
		}
		return nullptr;
	}

	/** How many of the node's pins, by its own count, have something wired to them, and what it calls the pins. */
	inline int32 CountWiredInputs(UMaterialExpression* Expression, TArray<FString>* OutNames = nullptr)
	{
		int32 Wired = 0;
		for (int32 InputIndex = 0; Expression; ++InputIndex)
		{
			FExpressionInput* Input = Expression->GetInput(InputIndex);
			if (!Input)
			{
				break;
			}
			Wired += Input->Expression ? 1 : 0;
			if (OutNames)
			{
				OutNames->Add(Expression->GetInputName(InputIndex).ToString());
			}
		}
		return Wired;
	}
}

// ---------------------------------------------------------------------------------------------
// A material, and what is written about where it lives
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2MaterialTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.Material",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDecompile2MaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("M_DcMaterial"), TEXT("Decompile2"));
	UObject* Asset = CompileAndLoad(*this, Fixture, MakeMaterialSource(TEXT("M_DcMaterial")), TEXT("M_DcMaterial"));
	if (!Asset)
	{
		return false;
	}

	// Auto with no output file is 2.0 text, at the decompiled-sources default.
	{
		FRequest Request;
		Request.Asset = Asset;
		const FResult Result = RunDreamShaderDecompileRequest(Request);
		TestTrue(FString::Printf(TEXT("the decompile succeeds (%s)"), *Describe(Result)), Result.bSucceeded);
		TestTrue(TEXT("the default output is a `.dss`"), Result.OutputFilePath.EndsWith(TEXT(".dss"), ESearchCase::IgnoreCase));
		if (Result.bSucceeded)
		{
			ParsesAs(*this, TEXT("M_DcMaterial.dss"), Result.SourceText);
			TestTrue(TEXT("the entry"), Result.SourceText.Contains(TEXT("export void M_DcMaterial(inout material")));
			const bool bUniforms = Result.SourceText.Contains(TEXT("uniform float3 Tint")) && Result.SourceText.Contains(TEXT("@group Look")) && Result.SourceText.Contains(TEXT("@slider 0.0 4.0"));
			TestTrue(TEXT("the uniforms, with their metadata"), bUniforms);
			if (!bUniforms)
			{
				AddInfo(FString::Printf(TEXT("decompiled text:\n%s"), *Result.SourceText));
			}
			TestTrue(TEXT("the settings"), Result.SourceText.Contains(TEXT("ShadingModel = Unlit")));
			// The hints the emitter left say what the variable and the region were called.
			TestTrue(FString::Printf(TEXT("the named local comes back under its name\n%s"), *Result.SourceText), Result.SourceText.Contains(TEXT("float3 Scaled")));
			TestTrue(TEXT("the region comes back"), Result.SourceText.Contains(TEXT("#pragma region Maths")));
			// Not asked to keep the path: the text does not pin the asset anywhere.
			TestFalse(TEXT("no `@name` without bKeepAssetPath"), Result.SourceText.Contains(TEXT("@name /Game")));
		}
	}

	// bKeepAssetPath, into a file that would derive another package: `/// @name` with the package the asset has.
	{
		FRequest Request;
		Request.Asset = Asset;
		Request.bKeepAssetPath = true;
		Request.OutputFilePath = FPaths::Combine(UE::DreamShader::GetSourceShaderDirectory(), TEXT("DreamShaderTests"), TEXT("Decompile2"), TEXT("Elsewhere"), TEXT("M_DcMaterial.dss"));
		const FResult Result = RunDreamShaderDecompileRequest(Request);
		TestTrue(FString::Printf(TEXT("keep path: succeeds (%s)"), *Describe(Result)), Result.bSucceeded);
		TestTrue(
			FString::Printf(TEXT("keep path: `@name` names the asset's package\n%s"), *Result.SourceText),
			Result.SourceText.Contains(FString::Printf(TEXT("@name %s/M_DcMaterial"), *Fixture.GetPackagePath())));
	}

	// bKeepAssetPath into the file that derives the asset's own package: nothing to say.
	{
		FRequest Request;
		Request.Asset = Asset;
		Request.bKeepAssetPath = true;
		Request.OutputFilePath = Fixture.GetSourceFilePath();
		const FResult Result = RunDreamShaderDecompileRequest(Request);
		TestTrue(FString::Printf(TEXT("keep path, own place: succeeds (%s)"), *Describe(Result)), Result.bSucceeded);
		TestFalse(FString::Printf(TEXT("keep path, own place: no `@name`\n%s"), *Result.SourceText), Result.SourceText.Contains(TEXT("@name /Game")));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// A ThinCustom pair
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2ThinCustomTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.ThinCustomPair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDecompile2ThinCustomTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FDreamShaderCompile2Fixture Fixture(TEXT("M_DcThinCustom"), TEXT("Decompile2"));
	UObject* Asset = CompileAndLoad(*this, Fixture, TEXT(
		"#pragma material(Backend = ThinCustom, ShadingModel = Unlit, BlendMode = Opaque)\n"
		// An alpha that is not 1: a float4 read only as `.rgb`, whose alpha is the 1 a float3 default is padded with,
		// decompiles as the float3 it cannot be told from.
		"uniform float4 Tint = float4(1, 0.5, 0.25, 0.5);\n"
		"uniform float Boost = 0.5;\n"
		"export void M_DcThinCustom(inout material m)\n"
		"{\n"
		"    m.EmissiveColor = Tint.rgb * Boost;\n"
		"}\n"), TEXT("M_DcThinCustom"));
	if (!Asset)
	{
		return false;
	}
	TestNotNull(TEXT("the addressable half of the pair is a material instance"), Cast<UMaterialInstanceConstant>(Asset));

	FRequest Request;
	Request.Asset = Asset;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the pair decompiles as its source, not as a `.dsi` (%s)"), *Describe(Result)), Result.bSucceeded);
	if (Result.bSucceeded)
	{
		TestTrue(TEXT("a `.dss`"), Result.OutputFilePath.EndsWith(TEXT(".dss"), ESearchCase::IgnoreCase));
		ParsesAs(*this, TEXT("M_DcThinCustom.dss"), Result.SourceText);
		TestTrue(FString::Printf(TEXT("the backend is said\n%s"), *Result.SourceText), Result.SourceText.Contains(TEXT("Backend = ThinCustom")));
		TestTrue(TEXT("the product is named after the pair, not after the hidden base"), Result.SourceText.Contains(TEXT("export void M_DcThinCustom(")));
		TestTrue(FString::Printf(TEXT("the uniforms\n%s"), *Result.SourceText), Result.SourceText.Contains(TEXT("uniform float4 Tint")) && Result.SourceText.Contains(TEXT("uniform float Boost")));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// Every product of a source in one text; a plain instance as a `.dsi`
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2SourceProductsTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.SourceProducts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDecompile2SourceProductsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FDreamShaderCompile2Fixture Fixture(TEXT("DcLibrary"), TEXT("Decompile2"));
	UObject* Inner = CompileAndLoad(*this, Fixture, TEXT(
		"export void MF_DcInner(float4 V, out float3 Head, out float Tail)\n"
		"{\n"
		"    Head = V.rgb;\n"
		"    Tail = V.a;\n"
		"}\n"
		"export float3 MF_DcOuter(float4 V, float Gain = 2.0)\n"
		"{\n"
		"    float3 H;\n"
		"    float T;\n"
		"    MF_DcInner(V, H, T);\n"
		"    return H * T * Gain;\n"
		"}\n"), TEXT("MF_DcInner"));
	if (!Inner)
	{
		return false;
	}
	Fixture.TrackObjectPath(Fixture.MakeObjectPath(TEXT("MF_DcOuter")));

	FRequest Request;
	Request.Asset = Inner;
	Request.Format = EFormat::Dss;
	Request.SourceFilePath = Fixture.GetSourceFilePath();
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the request succeeds (%s)"), *Describe(Result)), Result.bSucceeded);
	if (Result.bSucceeded)
	{
		ParsesAs(*this, TEXT("DcLibrary.dss"), Result.SourceText);
		TestTrue(TEXT("both exports are in the one text"), Result.SourceText.Contains(TEXT("MF_DcInner(")) && Result.SourceText.Contains(TEXT("export float3 MF_DcOuter(")));
		// The call between them is a call to the function of the file, not an extern to the asset the file makes.
		TestFalse(FString::Printf(TEXT("no extern to a product of the file\n%s"), *Result.SourceText), Result.SourceText.Contains(TEXT("extern")));
	}

	// One asset alone: the other export is an asset it calls, so it comes back as an extern with the whole interface.
	{
		UObject* Outer = LoadObject<UObject>(nullptr, *Fixture.MakeObjectPath(TEXT("MF_DcOuter")));
		if (TestNotNull(TEXT("the second export exists"), Outer))
		{
			FRequest Single;
			Single.Asset = Outer;
			Single.Format = EFormat::Dss;
			const FResult Alone = RunDreamShaderDecompileRequest(Single);
			TestTrue(FString::Printf(TEXT("one asset alone decompiles (%s)"), *Describe(Alone)), Alone.bSucceeded);
			TestTrue(FString::Printf(TEXT("and declares what it calls\n%s"), *Alone.SourceText), Alone.SourceText.Contains(TEXT("extern")) && Alone.SourceText.Contains(TEXT("@asset")));
			TestFalse(TEXT("from the asset's own interface, not inferred: no DSH9081"), HasCode(Alone, TEXT("DSH9081")));
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2InstanceTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.InstanceToDsi",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDecompile2InstanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("MI_DcInstance"), TEXT("Decompile2"), TEXT("dsi"));

	FString ParentPath;
	if (!Fixture.WriteSiblingSource(*this, TEXT("M_DcParent.dss"), TEXT(
		"#pragma material(ShadingModel = Unlit, BlendMode = Opaque)\n"
		"uniform float Gain = 0.5;\n"
		"uniform float3 Tint = float3(1, 0.5, 0.25);\n"
		"/// @static\n"
		"uniform bool UseWarm = true;\n"
		"export void M_DcParent(inout material m)\n"
		"{\n"
		"    float3 Colour = float3(0, 0.5, 1);\n"
		"    if (UseWarm)\n"
		"    {\n"
		"        Colour = float3(1, 0.5, 0);\n"
		"    }\n"
		"    m.EmissiveColor = Colour * Tint * Gain;\n"
		"}\n"), ParentPath))
	{
		return false;
	}
	Fixture.TrackObjectPath(Fixture.MakeObjectPath(TEXT("M_DcParent")));

	UObject* Asset = CompileAndLoad(*this, Fixture, TEXT(
		"#pragma instance(Parent = \"M_DcParent\")\n"
		"uniform float Gain = 2.0;\n"
		"/// @static\n"
		"uniform bool UseWarm = false;\n"), TEXT("MI_DcInstance"));
	if (!Asset)
	{
		return false;
	}

	FRequest Request;
	Request.Asset = Asset;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("a plain instance decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (Result.bSucceeded)
	{
		TestTrue(TEXT("as a `.dsi`"), Result.OutputFilePath.EndsWith(TEXT(".dsi"), ESearchCase::IgnoreCase));
		ParsesAs(*this, TEXT("MI_DcInstance.dsi"), Result.SourceText);
		TestTrue(FString::Printf(TEXT("the parent is named\n%s"), *Result.SourceText), Result.SourceText.Contains(TEXT("#pragma instance(Parent = ")) && Result.SourceText.Contains(TEXT("M_DcParent")));
		TestTrue(TEXT("the scalar override"), Result.SourceText.Contains(TEXT("uniform float Gain = 2.0")));
		TestTrue(TEXT("the static switch override, with its directive"), Result.SourceText.Contains(TEXT("@static")) && Result.SourceText.Contains(TEXT("uniform bool UseWarm = false")));
		// What equals the parent is not an override worth writing.
		TestFalse(TEXT("an untouched parameter is not written"), Result.SourceText.Contains(TEXT("Tint")));
	}

	// The same asset asked for as 1.x text is a contradiction the service refuses before any decompiler runs.
	{
		FRequest Legacy;
		Legacy.Asset = Asset;
		Legacy.Format = EFormat::Dss;
		Legacy.OutputFilePath = FPaths::Combine(FPaths::GetPath(Fixture.GetSourceFilePath()), TEXT("MI_DcInstance.dss"));
		const FResult Refused = RunDreamShaderDecompileRequest(Legacy);
		TestFalse(TEXT("an instance into a `.dss` is refused"), Refused.bSucceeded);
		TestTrue(FString::Printf(TEXT("with DSH9085 (%s)"), *Describe(Refused)), HasCode(Refused, TEXT("DSH9085")));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// A Convert node (Make / Break FloatN), whose pins no call can name
// ---------------------------------------------------------------------------------------------

#if DREAMSHADER_DECOMPILE2_TESTS_WITH_CONVERT
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2ConvertTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.ConvertNode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The reflected call read a Convert back as `UE.Convert()`: its inputs live in ConvertInputs, which no call can wire, and
// the catalog lists the one output the class default has, so a read of the second output became a read of the first.
// A material that broke a float4 of derivatives into two float2 pins decompiled to `UE.Convert(), UE.Convert()`. What
// each output computes is said instead, and the text is proved by building it and reading the build back.
bool FDreamShaderDecompile2ConvertTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	// The probe's name is the entry its text declares, and the product the rebuild makes.
	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcConvert"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}

	UMaterialExpressionVectorParameter* Pairs = Cast<UMaterialExpressionVectorParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionScalarParameter* Gain = Cast<UMaterialExpressionScalarParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionDotProduct* Dot = Cast<UMaterialExpressionDotProduct>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionDotProduct::StaticClass()));
	if (!TestNotNull(TEXT("the parameters"), Pairs) || !TestNotNull(TEXT("the parameters"), Gain) || !TestNotNull(TEXT("the dot product"), Dot))
	{
		return false;
	}
	Pairs->ParameterName = TEXT("DXY");
	Gain->ParameterName = TEXT("Gain");
	// VectorParameter's outputs are RGB, R, G, B, A and then RGBA.
	constexpr int32 RGBA = 5;

	using EConvertType = EMaterialExpressionConvertType;
	const auto MakeConvert = [this, Material](
		std::initializer_list<EConvertType> Inputs,
		std::initializer_list<EConvertType> Outputs,
		std::initializer_list<FMaterialExpressionConvertMapping> Mappings) -> UMaterialExpressionConvert*
	{
		UMaterialExpressionConvert* Convert = Cast<UMaterialExpressionConvert>(
			UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionConvert::StaticClass()));
		if (!TestNotNull(TEXT("a Convert node"), Convert))
		{
			return nullptr;
		}
		for (const EConvertType Type : Inputs)
		{
			Convert->ConvertInputs.AddDefaulted_GetRef().Type = Type;
		}
		for (const EConvertType Type : Outputs)
		{
			Convert->ConvertOutputs.AddDefaulted_GetRef().Type = Type;
		}
		Convert->ConvertMappings = Mappings;
		// The pins follow the arrays only once asked for; a wire to output 1 needs them.
		Convert->GetOutputs();
		return Convert;
	};

	// Mappings are (input, input channel, output, output channel).
	// The report's shape: a float4 of two derivative pairs broken into its float2 halves.
	UMaterialExpressionConvert* Break = MakeConvert(
		{ EConvertType::Vector4 }, { EConvertType::Vector2, EConvertType::Vector2 },
		{ { 0, 0, 0, 0 }, { 0, 1, 0, 1 }, { 0, 2, 1, 0 }, { 0, 3, 1, 1 } });
	// A wired scalar, an unwired input's default, and a channel no mapping fills: the output's default.
	UMaterialExpressionConvert* Make = MakeConvert(
		{ EConvertType::Scalar, EConvertType::Scalar }, { EConvertType::Vector3 },
		{ { 0, 0, 0, 0 }, { 1, 0, 0, 1 } });
	// Channels out of order: selections put together, as `v.wxy` is.
	UMaterialExpressionConvert* Shuffle = MakeConvert(
		{ EConvertType::Vector4 }, { EConvertType::Vector3 },
		{ { 0, 3, 0, 0 }, { 0, 0, 0, 1 }, { 0, 1, 0, 2 } });
	// A scalar is each of its channels.
	UMaterialExpressionConvert* Splat = MakeConvert({ EConvertType::Vector3 }, { EConvertType::Scalar }, { { 0, 2, 0, 0 } });
	// Nothing mapped at all: the output is its default.
	UMaterialExpressionConvert* Fixed = MakeConvert({}, { EConvertType::Scalar }, {});
	if (!Break || !Make || !Shuffle || !Splat || !Fixed)
	{
		return false;
	}
	Make->ConvertInputs[1].DefaultValue = FLinearColor(0.25f, 0.0f, 0.0f, 0.0f);
	Make->ConvertOutputs[0].DefaultValue = FLinearColor(0.0f, 0.0f, 0.75f, 0.0f);
	Fixed->ConvertOutputs[0].DefaultValue = FLinearColor(0.375f, 0.0f, 0.0f, 0.0f);

	Break->ConvertInputs[0].ExpressionInput.Connect(RGBA, Pairs);
	Make->ConvertInputs[0].ExpressionInput.Connect(0, Gain);
	Shuffle->ConvertInputs[0].ExpressionInput.Connect(RGBA, Pairs);
	Splat->ConvertInputs[0].ExpressionInput.Connect(0, Gain);
	Dot->A.Connect(0, Break);
	Dot->B.Connect(1, Break);
	Material->GetExpressionInputForProperty(MP_Roughness)->Connect(0, Dot);
	Material->GetExpressionInputForProperty(MP_EmissiveColor)->Connect(0, Make);
	Material->GetExpressionInputForProperty(MP_BaseColor)->Connect(0, Shuffle);
	Material->GetExpressionInputForProperty(MP_Metallic)->Connect(0, Splat);
	Material->GetExpressionInputForProperty(MP_Specular)->Connect(0, Fixed);

	const auto ExpectConvertRead = [this](const TCHAR* What, const FString& Text)
	{
		ExpectSnippets(*this, What, Text, {
			TEXT("m.Roughness = dot(DXY.xy, DXY.zw);"),
			TEXT("m.EmissiveColor = float3(Gain, 0.25, 0.75);"),
			TEXT("m.BaseColor = float3(DXY.w, DXY.xy);"),
			TEXT("m.Metallic = Gain;"),
			TEXT("m.Specular = 0.375;") });
		TestFalse(FString::Printf(TEXT("%s: no reflected Convert\n%s"), What, *Text), Text.Contains(TEXT("UE.Convert")));
	};

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectConvertRead(TEXT("the probe"), Result.SourceText);
	TestTrue(FString::Printf(TEXT("the rebuild is said to differ in its nodes: DSH9073 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9073")));
	TestFalse(FString::Printf(TEXT("no wire is dropped: no DSH9070 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9070")));
	TestFalse(FString::Printf(TEXT("no output is read as another: no DSH9072 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9072")));
	TestFalse(FString::Printf(TEXT("nothing is refused: no DSH9063 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9063")));

	// The proof: the text builds, and the build reads back as the same text.
	FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
	UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
	if (!Rebuilt)
	{
		return false;
	}
	FRequest Again;
	Again.Asset = Rebuilt;
	Again.Format = EFormat::Dss;
	const FResult Second = RunDreamShaderDecompileRequest(Again);
	TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
	if (Second.bSucceeded)
	{
		ExpectConvertRead(TEXT("the rebuild"), Second.SourceText);
	}
	return true;
}
#endif // DREAMSHADER_DECOMPILE2_TESTS_WITH_CONVERT

// ---------------------------------------------------------------------------------------------
// A Switch node, whose cases no call can name
// ---------------------------------------------------------------------------------------------

#if DREAMSHADER_DECOMPILE2_TESTS_WITH_SWITCH
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2SwitchTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.SwitchNode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The cases of a Switch are an array (Inputs), so the reflected call read one back with none -- `UE.Switch(SwitchValue =
// ..)`, which builds a Switch that has nothing to switch between. A case a new Switch adds has no name, which no call can
// wire; a Switch with such a case is written as the branches the engine makes of it (SwitchNamedCases: the node itself).
bool FDreamShaderDecompile2SwitchTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcSwitch"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}

	const auto Create = [Material](UClass* Class) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class); };
	UMaterialExpressionScalarParameter* Index = Cast<UMaterialExpressionScalarParameter>(Create(UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionVectorParameter* TintA = Cast<UMaterialExpressionVectorParameter>(Create(UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionVectorParameter* TintB = Cast<UMaterialExpressionVectorParameter>(Create(UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionConstant* Low = Cast<UMaterialExpressionConstant>(Create(UMaterialExpressionConstant::StaticClass()));
	UMaterialExpressionConstant* High = Cast<UMaterialExpressionConstant>(Create(UMaterialExpressionConstant::StaticClass()));
	UMaterialExpressionSwitch* Pick = Cast<UMaterialExpressionSwitch>(Create(UMaterialExpressionSwitch::StaticClass()));
	UMaterialExpressionSwitch* Fixed = Cast<UMaterialExpressionSwitch>(Create(UMaterialExpressionSwitch::StaticClass()));
	if (!TestTrue(TEXT("the probe's nodes"), Index && TintA && TintB && Low && High && Pick && Fixed))
	{
		return false;
	}
	Index->ParameterName = TEXT("Index");
	TintA->ParameterName = TEXT("TintA");
	TintB->ParameterName = TEXT("TintB");
	Low->R = 0.25f;
	High->R = 0.75f;

	// A new Switch comes with one unnamed case, which an unwired graph would leave open (and neither translator compiles).
	Pick->Inputs.Reset();
	Fixed->Inputs.Reset();
	const auto AddCase = [](UMaterialExpressionSwitch* Switch, const TCHAR* Name, UMaterialExpression* From)
	{
		FSwitchCustomInput& Case = Switch->Inputs.AddDefaulted_GetRef();
		Case.InputName = Name;
		Case.Input.Connect(0, From);
	};

	// Wired to a parameter: the branches, the default (ConstDefault, a scalar among float3s) last. Unnamed, as the
	// details panel adds them.
	AddCase(Pick, TEXT(""), TintA);
	AddCase(Pick, TEXT(""), TintB);
	Pick->SwitchValue.Connect(0, Index);
	Pick->ConstDefault = 0.5f;
	Material->GetExpressionInputForProperty(MP_EmissiveColor)->Connect(0, Pick);

	// Nothing wired to SwitchValue: its number picks the case once and for all (floor(1.5) = 1).
	AddCase(Fixed, TEXT(""), Low);
	AddCase(Fixed, TEXT(""), High);
	Fixed->ConstSwitchValue = 1.5f;
	Material->GetExpressionInputForProperty(MP_Roughness)->Connect(0, Fixed);

	const auto ExpectSwitchRead = [this](const TCHAR* What, const FString& Text)
	{
		ExpectSnippets(*this, What, Text, {
			TEXT("floor(Index)"),
			TEXT("0.0 == "),
			TEXT("1.0 == "),
			TEXT("m.Roughness = 0.75;") });
		TestFalse(FString::Printf(TEXT("%s: no reflected Switch\n%s"), What, *Text), Text.Contains(TEXT("UE.Switch")));
	};

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectSwitchRead(TEXT("the probe"), Result.SourceText);
	TestTrue(FString::Printf(TEXT("the branches are said: DSH9073 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9073")));
	TestTrue(FString::Printf(TEXT("the fixed pick is said: DSH9069 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9069")));
	TestFalse(FString::Printf(TEXT("no case is dropped: no DSH9070 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9070")));

	FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
	UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
	if (!Rebuilt)
	{
		return false;
	}
	FRequest Again;
	Again.Asset = Rebuilt;
	Again.Format = EFormat::Dss;
	const FResult Second = RunDreamShaderDecompileRequest(Again);
	TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
	if (Second.bSucceeded)
	{
		ExpectSwitchRead(TEXT("the rebuild"), Second.SourceText);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2SwitchNamedCasesTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.SwitchNamedCases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Switch whose cases are named is written as the node it is: the cases as the array's text, each wire by its case's
// name, as a Landscape layer blend is. The branch chain rebuilt If nodes where the asset had a Switch.
bool FDreamShaderDecompile2SwitchNamedCasesTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcSwitchNamed"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}

	const auto Create = [Material](UClass* Class) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class); };
	UMaterialExpressionScalarParameter* Index = Cast<UMaterialExpressionScalarParameter>(Create(UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionVectorParameter* Dry = Cast<UMaterialExpressionVectorParameter>(Create(UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionVectorParameter* Wet = Cast<UMaterialExpressionVectorParameter>(Create(UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionSwitch* Pick = Cast<UMaterialExpressionSwitch>(Create(UMaterialExpressionSwitch::StaticClass()));
	if (!TestTrue(TEXT("the probe's nodes"), Index && Dry && Wet && Pick))
	{
		return false;
	}
	Index->ParameterName = TEXT("Index");
	Dry->ParameterName = TEXT("DryTint");
	Wet->ParameterName = TEXT("WetTint");

	Pick->Inputs.Reset();
	for (const TPair<const TCHAR*, UMaterialExpression*>& Case : { TPair<const TCHAR*, UMaterialExpression*>(TEXT("Dry"), Dry), TPair<const TCHAR*, UMaterialExpression*>(TEXT("Wet"), Wet) })
	{
		FSwitchCustomInput& Added = Pick->Inputs.AddDefaulted_GetRef();
		Added.InputName = Case.Key;
		Added.Input.Connect(0, Case.Value);
	}
	Pick->SwitchValue.Connect(0, Index);
	Material->GetExpressionInputForProperty(MP_EmissiveColor)->Connect(0, Pick);

	const auto ExpectSwitchNode = [this](const TCHAR* What, const FString& Text)
	{
		ExpectSnippets(*this, What, Text, {
			TEXT("UE.Switch("),
			TEXT("SwitchValue = Index"),
			TEXT("Dry = "),
			TEXT("Wet = "),
			TEXT("Inputs = \"((InputName=\\\"Dry\\\"),(InputName=\\\"Wet\\\"))\"") });
		TestFalse(FString::Printf(TEXT("%s: no branch chain\n%s"), What, *Text), Text.Contains(TEXT("floor(")));
	};

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectSwitchNode(TEXT("the probe"), Result.SourceText);
	TestFalse(FString::Printf(TEXT("no case is dropped: no DSH9070 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9070")));

	FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
	UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
	if (!Rebuilt)
	{
		return false;
	}
	TArray<FString> CasePins;
	TestEqual(TEXT("the rebuilt Switch has its three pins wired"), CountWiredInputs(FindExpressionOfClass(Rebuilt, TEXT("MaterialExpressionSwitch")), &CasePins), 3);
	TestEqual(TEXT("the rebuilt Switch's pins"), FString::Join(CasePins, TEXT(", ")), FString(TEXT("SwitchValue, Default, Dry, Wet")));

	FRequest Again;
	Again.Asset = Rebuilt;
	Again.Format = EFormat::Dss;
	const FResult Second = RunDreamShaderDecompileRequest(Again);
	TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
	if (Second.bSucceeded)
	{
		ExpectSwitchNode(TEXT("the rebuild"), Second.SourceText);
	}
	return true;
}
#endif // DREAMSHADER_DECOMPILE2_TESTS_WITH_SWITCH

// ---------------------------------------------------------------------------------------------
// A StaticSwitch between static bools, switched on by another StaticSwitch
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2StaticSwitchOfStaticBoolsTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.StaticSwitchOfStaticBools",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A graph has no static `||`: the engine refuses arithmetic on a static bool, so `UseA || UseB` is a StaticSwitch on UseA
// between a StaticBool true and a StaticSwitch on UseB -- Ultra Dynamic Sky's Surface_Weather_Effects does exactly this.
// The switch hands on the static bool it picks, so a third StaticSwitch can switch on it. Read as a number, that third
// switch's condition was refused (DSH4319) and the function did not decompile.
bool FDreamShaderDecompile2StaticSwitchOfStaticBoolsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterialFunction::StaticClass(), TEXT("MF_DcStaticOr"));
	UMaterialFunction* Function = NewObject<UMaterialFunction>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe function"), Function))
	{
		return false;
	}

	const auto Create = [Function](UClass* Class) { return UMaterialEditingLibrary::CreateMaterialExpressionInFunction(Function, Class); };
	auto* UseA = Cast<UMaterialExpressionFunctionInput>(Create(UMaterialExpressionFunctionInput::StaticClass()));
	auto* UseB = Cast<UMaterialExpressionFunctionInput>(Create(UMaterialExpressionFunctionInput::StaticClass()));
	auto* Yes = Cast<UMaterialExpressionStaticBool>(Create(UMaterialExpressionStaticBool::StaticClass()));
	auto* No = Cast<UMaterialExpressionStaticBool>(Create(UMaterialExpressionStaticBool::StaticClass()));
	auto* JustB = Cast<UMaterialExpressionStaticSwitch>(Create(UMaterialExpressionStaticSwitch::StaticClass()));
	auto* Either = Cast<UMaterialExpressionStaticSwitch>(Create(UMaterialExpressionStaticSwitch::StaticClass()));
	auto* Warm = Cast<UMaterialExpressionConstant3Vector>(Create(UMaterialExpressionConstant3Vector::StaticClass()));
	auto* Cool = Cast<UMaterialExpressionConstant3Vector>(Create(UMaterialExpressionConstant3Vector::StaticClass()));
	auto* Pick = Cast<UMaterialExpressionStaticSwitch>(Create(UMaterialExpressionStaticSwitch::StaticClass()));
	auto* Output = Cast<UMaterialExpressionFunctionOutput>(Create(UMaterialExpressionFunctionOutput::StaticClass()));
	if (!TestTrue(TEXT("the probe's nodes"), UseA && UseB && Yes && No && JustB && Either && Warm && Cool && Pick && Output))
	{
		return false;
	}

	UseA->InputName = TEXT("UseA");
	UseA->InputType = FunctionInput_StaticBool;
	UseA->SortPriority = 0;
	UseB->InputName = TEXT("UseB");
	UseB->InputType = FunctionInput_StaticBool;
	UseB->SortPriority = 1;
	Yes->Value = 1;
	No->Value = 0;
	Warm->Constant = FLinearColor(1.0f, 0.5f, 0.0f);
	Cool->Constant = FLinearColor(0.0f, 0.5f, 1.0f);

	// JustB is UseB; Either is UseA || UseB; Pick switches on Either.
	JustB->Value.Connect(0, UseB);
	JustB->A.Connect(0, Yes);
	JustB->B.Connect(0, No);
	Either->Value.Connect(0, UseA);
	Either->A.Connect(0, Yes);
	Either->B.Connect(0, JustB);
	Pick->Value.Connect(0, Either);
	Pick->A.Connect(0, Warm);
	Pick->B.Connect(0, Cool);
	Output->OutputName = TEXT("Colour");
	Output->A.Connect(0, Pick);

	// Every switch is a `?:` on something static -- the reflected UE.StaticSwitch is for a Value the builder could not
	// see is static, and would build a run-time If in the outer switch's place.
	const auto ExpectStaticRead = [this](const TCHAR* What, const FString& Text)
	{
		ExpectSnippets(*this, What, Text, {
			TEXT("UseA ? "),
			TEXT("UseB ? "),
			TEXT("UE.StaticBool(Value = true)") });
		TestFalse(FString::Printf(TEXT("%s: no reflected StaticSwitch\n%s"), What, *Text), Text.Contains(TEXT("UE.StaticSwitch")));
	};

	FRequest Request;
	Request.Asset = Function;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestFalse(FString::Printf(TEXT("the outer switch's condition is a static bool: no DSH4319 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH4319")));
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectStaticRead(TEXT("the probe"), Result.SourceText);

	FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
	UMaterialFunction* Rebuilt = Cast<UMaterialFunction>(CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString()));
	if (!TestNotNull(TEXT("the rebuild is a material function"), Rebuilt))
	{
		return false;
	}

	// The same three static switches, the outer one on the middle one: nothing became a run-time If.
	int32 Switches = 0;
	int32 SwitchesOnASwitch = 0;
	int32 Ifs = 0;
	for (const TObjectPtr<UMaterialExpression>& Expression : Rebuilt->GetExpressions())
	{
		if (const UMaterialExpressionStaticSwitch* Switch = Cast<UMaterialExpressionStaticSwitch>(Expression.Get()))
		{
			++Switches;
			SwitchesOnASwitch += Cast<UMaterialExpressionStaticSwitch>(Switch->Value.Expression) != nullptr ? 1 : 0;
		}
		Ifs += Expression && Expression->GetClass()->GetName().Equals(TEXT("MaterialExpressionIf"), ESearchCase::CaseSensitive) ? 1 : 0;
	}
	TestEqual(TEXT("the rebuild has the three StaticSwitch nodes"), Switches, 3);
	TestEqual(TEXT("the outer one switches on the middle one"), SwitchesOnASwitch, 1);
	TestEqual(TEXT("the rebuild has no If"), Ifs, 0);

	FRequest Again;
	Again.Asset = Rebuilt;
	Again.Format = EFormat::Dss;
	const FResult Second = RunDreamShaderDecompileRequest(Again);
	TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
	if (Second.bSucceeded)
	{
		ExpectStaticRead(TEXT("the rebuild"), Second.SourceText);
		TestEqual(TEXT("the rebuild reads back as the same text"), Second.SourceText, Result.SourceText);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// `&&`, `||` and `!` over static bools
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2StaticLogicTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.StaticLogic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Over numbers `a && b` is a Multiply, `a || b` a Max and `!a` a `1 - a`; over static bools the engine refuses all three
// ("Operation not supported on a Static Bool"), and a StaticSwitch reading one cannot switch. So over static bools they
// are StaticSwitch nodes between StaticBools, and the decompile reads those back as the operators.
bool FDreamShaderDecompile2StaticLogicTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FString Name = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcStaticLogic")).ToString();
	const FString Source = FString(TEXT(
		"#pragma material(ShadingModel = Unlit, BlendMode = Opaque)\n"
		"\n"
		"/// @static\n"
		"uniform bool UseA = true;\n"
		"/// @static\n"
		"uniform bool UseB = false;\n"
		"\n"
		"export void {NAME}(inout material m)\n"
		"{\n"
		"    m.EmissiveColor = (UseA && UseB) ? float3(1, 0, 0) : float3(0, 0, 1);\n"
		"    m.Roughness = (UseA || !UseB) ? 0.25 : 0.75;\n"
		"}\n")).Replace(TEXT("{NAME}"), *Name, ESearchCase::CaseSensitive);

	// `&&`, `||`, `!` and the two `?:` are five StaticSwitch nodes over four StaticBools, and nothing does arithmetic.
	const auto ExpectSwitches = [this](const TCHAR* What, UObject* Asset)
	{
		UMaterialInterface* Interface = Cast<UMaterialInterface>(Asset);
		UMaterial* Material = Interface ? Interface->GetMaterial() : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s is a material"), What), Material))
		{
			return;
		}
		TMap<FString, int32> Classes;
		for (UMaterialExpression* Expression : Material->GetExpressions())
		{
			if (Expression)
			{
				++Classes.FindOrAdd(Expression->GetClass()->GetName());
			}
		}
		TestEqual(FString::Printf(TEXT("%s: five StaticSwitch nodes"), What), Classes.FindRef(TEXT("MaterialExpressionStaticSwitch")), 5);
		TestEqual(FString::Printf(TEXT("%s: four StaticBool nodes"), What), Classes.FindRef(TEXT("MaterialExpressionStaticBool")), 4);
		for (const TCHAR* Arithmetic : { TEXT("MaterialExpressionMultiply"), TEXT("MaterialExpressionMax"), TEXT("MaterialExpressionSubtract"), TEXT("MaterialExpressionIf") })
		{
			TestEqual(FString::Printf(TEXT("%s: no %s"), What, Arithmetic), Classes.FindRef(Arithmetic), 0);
		}
	};
	const auto ExpectOperators = [this](const TCHAR* What, const FString& Text)
	{
		ExpectSnippets(*this, What, Text, { TEXT("UseA && UseB"), TEXT("UseA || !UseB") });
		TestFalse(FString::Printf(TEXT("%s: no StaticBool call left\n%s"), What, *Text), Text.Contains(TEXT("UE.StaticBool")));
	};

	FDreamShaderCompile2Fixture Fixture(Name, TEXT("Decompile2"));
	UObject* Built = CompileAndLoad(*this, Fixture, Source, *Name);
	if (!Built)
	{
		return false;
	}
	ExpectSwitches(TEXT("the build"), Built);

	FRequest Request;
	Request.Asset = Built;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the build decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ExpectOperators(TEXT("the decompile"), Result.SourceText);

	FDreamShaderCompile2Fixture Again(Name, TEXT("Decompile2Back"));
	UObject* Rebuilt = CompileAndLoad(*this, Again, Result.SourceText, *Name);
	if (!Rebuilt)
	{
		return false;
	}
	ExpectSwitches(TEXT("the rebuild"), Rebuilt);
	return true;
}

// ---------------------------------------------------------------------------------------------
// A custom-output class that is also a value: VertexInterpolator
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2VertexInterpolatorTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.VertexInterpolatorNode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A custom-output node was read back with no output at all, the shape of `UE.ClearCoatNormalCustomOutput(...);`. A
// VertexInterpolator is one and hands its value on through its PS pin, so a material that read it did not decompile:
// the read pointed at an output the node did not have (DSH9088).
bool FDreamShaderDecompile2VertexInterpolatorTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcInterpolator"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}

	UMaterialExpressionVectorParameter* Tint = Cast<UMaterialExpressionVectorParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionVertexInterpolator* Interpolator = Cast<UMaterialExpressionVertexInterpolator>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVertexInterpolator::StaticClass()));
	if (!TestTrue(TEXT("the probe's nodes"), Tint && Interpolator))
	{
		return false;
	}
	Tint->ParameterName = TEXT("Tint");
	// VectorParameter's output 0 is its RGB.
	Interpolator->Input.Connect(0, Tint);
	Material->GetExpressionInputForProperty(MP_EmissiveColor)->Connect(0, Interpolator);

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectSnippets(*this, TEXT("the probe"), Result.SourceText, { TEXT("m.EmissiveColor = UE.VertexInterpolator(") });
	TestFalse(FString::Printf(TEXT("no output is read as another: no DSH9072 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9072")));

	FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
	UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
	if (!Rebuilt)
	{
		return false;
	}
	FRequest Again;
	Again.Asset = Rebuilt;
	Again.Format = EFormat::Dss;
	const FResult Second = RunDreamShaderDecompileRequest(Again);
	TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
	if (Second.bSucceeded)
	{
		ExpectSnippets(*this, TEXT("the rebuild"), Second.SourceText, { TEXT("m.EmissiveColor = UE.VertexInterpolator(") });
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// Pins kept in an array of the node's own: the Landscape layer blend, grass and physical-material outputs
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2LandscapeNodesTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.LandscapeNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A LandscapeLayerBlend, a LandscapeGrassOutput and a LandscapePhysicalMaterialOutput keep their pins in an array of
// structs and name each after what the entry holds: `Layer Grass`, the grass entry's name, the physical material's.
// Those wires were dropped (DSH9070) and the arrays with them (DSH9068). The array is written back as the text
// ImportText reads, and each pin by its name, which the emitter finds on the node once the array is on it.
bool FDreamShaderDecompile2LandscapeNodesTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcLandscape"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}

	// Loaded, so the reference in the array's text finds it both ways.
	UObject* PhysicalMaterial = LoadObject<UObject>(nullptr, TEXT("/Engine/EngineMaterials/PhysMat_Ice.PhysMat_Ice"));
	UMaterialExpressionVectorParameter* GrassColor = Cast<UMaterialExpressionVectorParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionVectorParameter* RockColor = Cast<UMaterialExpressionVectorParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionScalarParameter* RockHeight = Cast<UMaterialExpressionScalarParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionScalarParameter* Density = Cast<UMaterialExpressionScalarParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpression* Blend = CreateExpressionByPath(Material, TEXT("/Script/Landscape.MaterialExpressionLandscapeLayerBlend"));
	UMaterialExpression* Grass = CreateExpressionByPath(Material, TEXT("/Script/Landscape.MaterialExpressionLandscapeGrassOutput"));
	UMaterialExpression* Physical = CreateExpressionByPath(Material, TEXT("/Script/Landscape.MaterialExpressionLandscapePhysicalMaterialOutput"));
	if (!TestTrue(TEXT("the probe's nodes"), PhysicalMaterial && GrassColor && RockColor && RockHeight && Density && Blend && Grass && Physical))
	{
		return false;
	}
	GrassColor->ParameterName = TEXT("GrassColor");
	RockColor->ParameterName = TEXT("RockColor");
	RockHeight->ParameterName = TEXT("RockHeight");
	Density->ParameterName = TEXT("Density");

	// Pins, in the node's order: Layer Grass, Layer Rock, Height Rock (a height blend has two).
	const bool bArraysSet =
		ImportPropertyText(Blend, TEXT("Layers"), TEXT("((LayerName=\"Grass\"),(LayerName=\"Rock\",BlendType=LB_HeightBlend,PreviewWeight=0.5))"))
		&& ImportPropertyText(Grass, TEXT("GrassTypes"), TEXT("((Name=\"Meadow\"))"))
		&& ImportPropertyText(Physical, TEXT("Inputs"), TEXT("((PhysicalMaterial=\"/Engine/EngineMaterials/PhysMat_Ice.PhysMat_Ice\"))"));
	if (!TestTrue(TEXT("the arrays are set"), bArraysSet)
		|| !TestTrue(TEXT("the blend has three pins"), Blend->GetInput(2) != nullptr && Blend->GetInput(3) == nullptr))
	{
		return false;
	}
	// VectorParameter's output 0 is its RGB.
	Blend->GetInput(0)->Connect(0, GrassColor);
	Blend->GetInput(1)->Connect(0, RockColor);
	Blend->GetInput(2)->Connect(0, RockHeight);
	Grass->GetInput(0)->Connect(0, Density);
	Physical->GetInput(0)->Connect(0, RockHeight);
	Material->GetExpressionInputForProperty(MP_BaseColor)->Connect(0, Blend);

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	const auto ExpectLandscapeText = [this](const TCHAR* What, const FString& Text)
	{
		ExpectSnippets(*this, What, Text, {
			TEXT("UE.LandscapeLayerBlend("),
			TEXT("Layer_Grass = "),
			TEXT("Layer_Rock = "),
			TEXT("Height_Rock = RockHeight"),
			TEXT("LayerName=\\\"Rock\\\""),
			TEXT("BlendType=LB_HeightBlend"),
			TEXT("UE.LandscapeGrassOutput("),
			TEXT("Meadow = Density"),
			TEXT("UE.LandscapePhysicalMaterialOutput("),
			TEXT("PhysMat_Ice = RockHeight"),
			TEXT("PhysMat_Ice.PhysMat_Ice"),
		});
	};
	ExpectLandscapeText(TEXT("the probe"), Result.SourceText);
	TestFalse(FString::Printf(TEXT("no wire is dropped: no DSH9070 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9070")));
	TestFalse(FString::Printf(TEXT("no array is dropped: no DSH9068 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9068")));

	FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
	UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
	if (!Rebuilt)
	{
		return false;
	}

	TArray<FString> BlendPins;
	UMaterialExpression* RebuiltBlend = FindExpressionOfClass(Rebuilt, TEXT("MaterialExpressionLandscapeLayerBlend"));
	TestEqual(TEXT("the rebuilt blend's three pins are wired"), CountWiredInputs(RebuiltBlend, &BlendPins), 3);
	TestEqual(TEXT("the rebuilt blend's pins"), FString::Join(BlendPins, TEXT(", ")), FString(TEXT("Layer Grass, Layer Rock, Height Rock")));
	TestEqual(TEXT("the rebuilt grass output is wired"), CountWiredInputs(FindExpressionOfClass(Rebuilt, TEXT("MaterialExpressionLandscapeGrassOutput"))), 1);
	TestEqual(TEXT("the rebuilt physical-material output is wired"), CountWiredInputs(FindExpressionOfClass(Rebuilt, TEXT("MaterialExpressionLandscapePhysicalMaterialOutput"))), 1);

	FRequest Again;
	Again.Asset = Rebuilt;
	Again.Format = EFormat::Dss;
	const FResult Second = RunDreamShaderDecompileRequest(Again);
	TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
	if (Second.bSucceeded)
	{
		ExpectLandscapeText(TEXT("the rebuild"), Second.SourceText);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2LandscapeMaterialLayersTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.LandscapeMaterialLayers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A layer blend of material-attribute layers is itself material attributes: the engine answers MCT_Unknown for its
// output, and a float stood in for it, which nothing could assign to the material.
bool FDreamShaderDecompile2LandscapeMaterialLayersTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcLandscapeLayers"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}
	Material->bUseMaterialAttributes = true;

	UMaterialExpressionVectorParameter* SandColor = Cast<UMaterialExpressionVectorParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionVectorParameter* SnowColor = Cast<UMaterialExpressionVectorParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionMakeMaterialAttributes* Sand = Cast<UMaterialExpressionMakeMaterialAttributes>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionMakeMaterialAttributes::StaticClass()));
	UMaterialExpressionMakeMaterialAttributes* Snow = Cast<UMaterialExpressionMakeMaterialAttributes>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionMakeMaterialAttributes::StaticClass()));
	UMaterialExpression* Blend = CreateExpressionByPath(Material, TEXT("/Script/Landscape.MaterialExpressionLandscapeLayerBlend"));
	if (!TestTrue(TEXT("the probe's nodes"), SandColor && SnowColor && Sand && Snow && Blend))
	{
		return false;
	}
	SandColor->ParameterName = TEXT("SandColor");
	SnowColor->ParameterName = TEXT("SnowColor");
	Sand->BaseColor.Connect(0, SandColor);
	Snow->BaseColor.Connect(0, SnowColor);
	if (!TestTrue(TEXT("the layers are set"), ImportPropertyText(Blend, TEXT("Layers"), TEXT("((LayerName=\"Sand\"),(LayerName=\"Snow\"))"))))
	{
		return false;
	}
	Blend->GetInput(0)->Connect(0, Sand);
	Blend->GetInput(1)->Connect(0, Snow);
	Material->GetExpressionInputForProperty(MP_MaterialAttributes)->Connect(0, Blend);

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectSnippets(*this, TEXT("the probe"), Result.SourceText, { TEXT("UE.LandscapeLayerBlend("), TEXT("Layer_Sand = "), TEXT("Layer_Snow = ") });

	FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
	UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
	if (!Rebuilt)
	{
		return false;
	}
	UMaterialExpression* RebuiltBlend = FindExpressionOfClass(Rebuilt, TEXT("MaterialExpressionLandscapeLayerBlend"));
	TestEqual(TEXT("the rebuilt blend's two layers are wired"), CountWiredInputs(RebuiltBlend), 2);
	TestTrue(TEXT("the rebuilt blend is material attributes"), RebuiltBlend && RebuiltBlend->IsResultMaterialAttributes(0));

	FRequest Again;
	Again.Asset = Rebuilt;
	Again.Format = EFormat::Dss;
	const FResult Second = RunDreamShaderDecompileRequest(Again);
	TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
	if (Second.bSucceeded)
	{
		ExpectSnippets(*this, TEXT("the rebuild"), Second.SourceText, { TEXT("UE.LandscapeLayerBlend("), TEXT("Layer_Sand = "), TEXT("Layer_Snow = ") });
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// A pin declared as the material's own input type: SubstrateShadingModels' ShadingModel
// ---------------------------------------------------------------------------------------------

#if DREAMSHADER_WITH_SUBSTRATE_BUILTINS
namespace UE::DreamShader::Editor::Private::Decompile2Tests
{
	/** The SubstrateShadingModels node of a material, and whether a ShadingModel node is wired to its ShadingModel pin. */
	inline bool ReadsComputedShadingModel(UObject* Asset, bool& bOutHasNode)
	{
		bOutHasNode = false;
		const UMaterial* Material = Cast<UMaterial>(Asset);
		if (!Material)
		{
			return false;
		}
		for (const TObjectPtr<UMaterialExpression>& Expression : Material->GetExpressions())
		{
			if (const UMaterialExpressionSubstrateShadingModels* Node = Cast<UMaterialExpressionSubstrateShadingModels>(Expression.Get()))
			{
				bOutHasNode = true;
				UMaterialExpression* Source = Node->ShadingModel.GetTracedInput().Expression;
				return Source && Source->IsA<UMaterialExpressionShadingModel>();
			}
		}
		return false;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2ShadingModelPinTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.SubstrateShadingModelPin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// SubstrateShadingModels declares its ShadingModel pin as an FShadingModelMaterialInput, the type of the material's own
// pin, and the reflection helpers took only FExpressionInput and FMaterialAttributesInput for pins: the catalog listed no
// such pin, the decompiler dropped its wire (DSH9070), and `Substrate = Bridge` left a computed shading model off the node.
bool FDreamShaderDecompile2ShadingModelPinTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	// The catalog has the pin, and does not ask for it: unwired, the node reads its ShadingModelOverride.
	{
		const UE::DreamShader::IR::FBuiltinCatalog& Catalog = ::UE::DreamShader::Editor::Compiler::GetDreamShaderBuiltinCatalog();
		const int32 EntryIndex = Catalog.FindExpression(TEXT("Substrate"), TEXT("ShadingModels"));
		if (TestTrue(TEXT("the catalog lists Substrate.ShadingModels"), Catalog.Expressions.IsValidIndex(EntryIndex)))
		{
			const UE::DreamShader::IR::FCatalogExpression& Entry = Catalog.Expressions[EntryIndex];
			const int32 PinIndex = Entry.FindInput(TEXT("ShadingModel"));
			if (TestTrue(TEXT("with a ShadingModel pin"), PinIndex != INDEX_NONE))
			{
				TestFalse(TEXT("that a call may leave open"), Entry.Inputs[PinIndex].bRequired);
			}
		}
	}

	// A graph that wires it decompiles with the wire.
	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcShadingModelPin"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}
	UMaterialExpressionVectorParameter* Tint = Cast<UMaterialExpressionVectorParameter>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionShadingModel* Model = Cast<UMaterialExpressionShadingModel>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionShadingModel::StaticClass()));
	UMaterialExpressionSubstrateShadingModels* Surface = Cast<UMaterialExpressionSubstrateShadingModels>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionSubstrateShadingModels::StaticClass()));
	if (!TestTrue(TEXT("the probe's nodes"), Tint && Model && Surface))
	{
		return false;
	}
	Tint->ParameterName = TEXT("Tint");
	Model->ShadingModel = MSM_Subsurface;
	Surface->BaseColor.Connect(0, Tint);
	Surface->ShadingModel.Connect(0, Model);
	Material->GetExpressionInputForProperty(MP_FrontMaterial)->Connect(0, Surface);

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectSnippets(*this, TEXT("the probe"), Result.SourceText, { TEXT("Substrate.ShadingModels("), TEXT("ShadingModel = UE.ShadingModel(") });
	TestFalse(FString::Printf(TEXT("no wire is dropped: no DSH9070 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9070")));

	// A Substrate material builds where Substrate is on; the pin is wired again there.
	if (!Substrate::IsSubstrateEnabled())
	{
		AddInfo(TEXT("Substrate is off in this project: the rebuild of the probe and `Substrate = Bridge` are not checked."));
		return true;
	}
	{
		FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
		UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
		bool bHasNode = false;
		TestTrue(TEXT("the rebuilt ShadingModels node reads the ShadingModel node"), Rebuilt && ReadsComputedShadingModel(Rebuilt, bHasNode));
		TestTrue(TEXT("the rebuild has a ShadingModels node"), bHasNode);
	}

	// `Substrate = Bridge` moves a computed shading model onto the node, as the engine's own conversion does (and keeps it
	// on the material too).
	{
		const FString BridgeName = TEXT("M_DcBridgeShadingModel");
		FDreamShaderCompile2Fixture Fixture(BridgeName, TEXT("Decompile2"));
		UObject* Bridged = CompileAndLoad(*this, Fixture, TEXT(
			"#pragma material(Substrate = Bridge)\n"
			"export void M_DcBridgeShadingModel(inout material m)\n"
			"{\n"
			"    m.BaseColor = float3(0.8, 0.2, 0.2);\n"
			"    m.ShadingModel = UE.ShadingModel(ShadingModel = Subsurface);\n"
			"}\n"), *BridgeName);
		bool bHasNode = false;
		TestTrue(TEXT("the bridge wires the computed shading model to the node's ShadingModel pin"), Bridged && ReadsComputedShadingModel(Bridged, bHasNode));
		TestTrue(TEXT("the bridge made a ShadingModels node"), bHasNode);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2SubstrateNodesByNameTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.SubstrateNodesByName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Transmittance-To-MFP on a slab's SSS MFP came back as `Transmittance = ..., Thickness = ...` on the slab, and a
// Coverage Weight as `Slab * w` in a local called Multiply: graph-exact, but a search of the text for either node found
// nothing, and read as a node lost and a node turned into another. Each is the call it is unless the readable form is
// asked for. And the Lerp's A, which nothing is wired to, is written in its place, not after Alpha.
bool FDreamShaderDecompile2SubstrateNodesByNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	const FName ProbeName = MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("M_DcSubstrateNodes"));
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), ProbeName, RF_Transient);
	if (!TestNotNull(TEXT("the probe material"), Material))
	{
		return false;
	}
	const auto Create = [Material](UClass* Class) { return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class); };
	UMaterialExpressionVectorParameter* Topcoat = Cast<UMaterialExpressionVectorParameter>(Create(UMaterialExpressionVectorParameter::StaticClass()));
	UMaterialExpressionScalarParameter* Thickness = Cast<UMaterialExpressionScalarParameter>(Create(UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionScalarParameter* Rough = Cast<UMaterialExpressionScalarParameter>(Create(UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionScalarParameter* Coat = Cast<UMaterialExpressionScalarParameter>(Create(UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionScalarParameter* Mask = Cast<UMaterialExpressionScalarParameter>(Create(UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionScalarParameter* UseTopcoat = Cast<UMaterialExpressionScalarParameter>(Create(UMaterialExpressionScalarParameter::StaticClass()));
	UMaterialExpressionMultiply* Masked = Cast<UMaterialExpressionMultiply>(Create(UMaterialExpressionMultiply::StaticClass()));
	UMaterialExpressionLinearInterpolate* Lerp = Cast<UMaterialExpressionLinearInterpolate>(Create(UMaterialExpressionLinearInterpolate::StaticClass()));
	UMaterialExpressionSubstrateTransmittanceToMFP* ToMfp = Cast<UMaterialExpressionSubstrateTransmittanceToMFP>(Create(UMaterialExpressionSubstrateTransmittanceToMFP::StaticClass()));
	UMaterialExpressionSubstrateSlabBSDF* Slab = Cast<UMaterialExpressionSubstrateSlabBSDF>(Create(UMaterialExpressionSubstrateSlabBSDF::StaticClass()));
	UMaterialExpressionSubstrateWeight* Weight = Cast<UMaterialExpressionSubstrateWeight>(Create(UMaterialExpressionSubstrateWeight::StaticClass()));
	if (!TestTrue(TEXT("the probe's nodes"), Topcoat && Thickness && Rough && Coat && Mask && UseTopcoat && Masked && Lerp && ToMfp && Slab && Weight))
	{
		return false;
	}
	Topcoat->ParameterName = TEXT("Topcoat");
	Thickness->ParameterName = TEXT("Thickness");
	Rough->ParameterName = TEXT("Rough");
	Coat->ParameterName = TEXT("Coat");
	Mask->ParameterName = TEXT("Mask");
	UseTopcoat->ParameterName = TEXT("UseTopcoat");

	// VectorParameter's output 0 is its RGB.
	ToMfp->TransmittanceColor.Connect(0, Topcoat);
	ToMfp->Thickness.Connect(0, Thickness);
	Slab->Roughness.Connect(0, Rough);
	Slab->SSSMFP.Connect(0, ToMfp);
	Masked->A.Connect(0, Coat);
	Masked->B.Connect(0, Mask);
	Lerp->ConstA = 0.0f;
	Lerp->B.Connect(0, Masked);
	Lerp->Alpha.Connect(0, UseTopcoat);
	Weight->A.Connect(0, Slab);
	Weight->Weight.Connect(0, Lerp);
	Material->GetExpressionInputForProperty(MP_FrontMaterial)->Connect(0, Weight);

	const auto ExpectNodes = [this](const TCHAR* What, const FString& Text)
	{
		ExpectSnippets(*this, What, Text, {
			TEXT("Substrate.TransmittanceToMFP("),
			TEXT("TransmittanceColor = "),
			TEXT("SSSMFP = "),
			TEXT("Substrate.Weight("),
			TEXT("UE.LinearInterpolate(A = 0.0, B = ") });
		TestFalse(FString::Printf(TEXT("%s: no sugar argument on the slab\n%s"), What, *Text), Text.Contains(TEXT("Transmittance = ")));
	};

	FRequest Request;
	Request.Asset = Material;
	Request.Format = EFormat::Dss;
	const FResult Result = RunDreamShaderDecompileRequest(Request);
	TestTrue(FString::Printf(TEXT("the probe decompiles (%s)"), *Describe(Result)), Result.bSucceeded);
	if (!Result.bSucceeded)
	{
		return false;
	}
	ParsesAs(*this, ProbeName.ToString() + TEXT(".dss"), Result.SourceText);
	ExpectNodes(TEXT("the probe"), Result.SourceText);

	// The readable form keeps the sugar, which builds the same two nodes.
	FRequest ReadableRequest = Request;
	ReadableRequest.bReadable = true;
	const FResult Readable = RunDreamShaderDecompileRequest(ReadableRequest);
	TestTrue(FString::Printf(TEXT("the probe decompiles readable (%s)"), *Describe(Readable)), Readable.bSucceeded);
	ExpectSnippets(*this, TEXT("readable"), Readable.SourceText, { TEXT("Transmittance = "), TEXT("Thickness = Thickness") });
	TestFalse(FString::Printf(TEXT("readable: the weight is an operator\n%s"), *Readable.SourceText), Readable.SourceText.Contains(TEXT("Substrate.Weight(")));
	// ...in a local named after the node it is, not after the Multiply it is spelled with.
	TestTrue(FString::Printf(TEXT("readable: the weight's local says Weight\n%s"), *Readable.SourceText), Readable.SourceText.Contains(TEXT("Substrate SubstrateWeight = ")));

	if (!Substrate::IsSubstrateEnabled())
	{
		AddInfo(TEXT("Substrate is off in this project: the rebuilds are not checked."));
		return true;
	}

	const auto ExpectRebuiltNodes = [this](const TCHAR* What, UObject* Rebuilt)
	{
		const UMaterialExpressionSubstrateSlabBSDF* RebuiltSlab = Cast<UMaterialExpressionSubstrateSlabBSDF>(FindExpressionOfClass(Rebuilt, TEXT("MaterialExpressionSubstrateSlabBSDF")));
		UMaterialExpression* MfpSource = RebuiltSlab ? RebuiltSlab->SSSMFP.GetTracedInput().Expression : nullptr;
		TestTrue(FString::Printf(TEXT("%s: the slab's SSS MFP reads a Transmittance-To-MFP"), What), MfpSource && MfpSource->IsA<UMaterialExpressionSubstrateTransmittanceToMFP>());
		TestEqual(FString::Printf(TEXT("%s: whose two pins are wired"), What), CountWiredInputs(MfpSource), 2);
		TestEqual(FString::Printf(TEXT("%s: a Coverage Weight with both pins wired"), What),
			CountWiredInputs(FindExpressionOfClass(Rebuilt, TEXT("MaterialExpressionSubstrateWeight"))), 2);
	};

	{
		FDreamShaderCompile2Fixture Fixture(ProbeName.ToString(), TEXT("Decompile2"));
		UObject* Rebuilt = CompileAndLoad(*this, Fixture, Result.SourceText, *ProbeName.ToString());
		if (!Rebuilt)
		{
			return false;
		}
		ExpectRebuiltNodes(TEXT("the rebuild"), Rebuilt);
		FRequest Again;
		Again.Asset = Rebuilt;
		Again.Format = EFormat::Dss;
		const FResult Second = RunDreamShaderDecompileRequest(Again);
		TestTrue(FString::Printf(TEXT("the rebuild decompiles (%s)"), *Describe(Second)), Second.bSucceeded);
		if (Second.bSucceeded)
		{
			ExpectNodes(TEXT("the rebuild"), Second.SourceText);
		}
	}
	if (Readable.bSucceeded)
	{
		const FString ReadableName = ProbeName.ToString() + TEXT("_Readable");
		FDreamShaderCompile2Fixture Fixture(ReadableName, TEXT("Decompile2"));
		UObject* Rebuilt = CompileAndLoad(*this, Fixture, Readable.SourceText.Replace(*ProbeName.ToString(), *ReadableName, ESearchCase::CaseSensitive), *ReadableName);
		if (Rebuilt)
		{
			ExpectRebuiltNodes(TEXT("the readable rebuild"), Rebuilt);
		}
	}
	return true;
}
#endif // DREAMSHADER_WITH_SUBSTRATE_BUILTINS

// ---------------------------------------------------------------------------------------------
// Refusals, and the tools seam's own small functions
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2RefusalsTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler2.Decompile.Refusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDecompile2RefusalsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("M_DcRefusals"), TEXT("Decompile2"));
	UObject* Asset = CompileAndLoad(*this, Fixture, MakeMaterialSource(TEXT("M_DcRefusals")), TEXT("M_DcRefusals"));
	if (!Asset)
	{
		return false;
	}

	// The format and the file's extension say different things.
	{
		FRequest Request;
		Request.Asset = Asset;
		Request.Format = EFormat::Dss;
		Request.OutputFilePath = FPaths::ChangeExtension(Fixture.GetSourceFilePath(), TEXT("dsm"));
		const FResult Result = RunDreamShaderDecompileRequest(Request);
		TestFalse(TEXT("Dss into a `.dsm` is refused"), Result.bSucceeded);
		TestTrue(FString::Printf(TEXT("with DSH9085 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9085")));
		TestFalse(TEXT("and the error line is filled"), Result.Error.IsEmpty() && Result.Diagnostics.Num() == 0);
	}

	// An asset no source makes.
	{
		FRequest Request;
		Request.Asset = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
		Request.Format = EFormat::Dss;
		if (TestNotNull(TEXT("the engine's default texture loads"), Request.Asset))
		{
			const FResult Result = RunDreamShaderDecompileRequest(Request);
			TestFalse(TEXT("a texture is refused"), Result.bSucceeded);
			TestTrue(FString::Printf(TEXT("with DSH9060 or DSH9086 (%s)"), *Describe(Result)), HasCode(Result, TEXT("DSH9060")) || HasCode(Result, TEXT("DSH9086")));
		}
	}

	// No asset at all.
	{
		FRequest Request;
		Request.Format = EFormat::Dss;
		const FResult Result = RunDreamShaderDecompileRequest(Request);
		TestFalse(TEXT("no asset is refused"), Result.bSucceeded);
		TestFalse(TEXT("and says why"), DescribeDreamShaderDecompileFailure(Result).IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompile2ToolsTest,
	"DreamShader.Compiler2.Decompile.Tools",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDecompile2ToolsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Decompile2Tests;

	// Auto follows the output file; Dss and Legacy are what they say.
	TestTrue(TEXT("Auto + .dsm -> Legacy"), ResolveDreamShaderDecompileFormat(EFormat::Auto, TEXT("X/M.dsm")) == EFormat::Legacy);
	TestTrue(TEXT("Auto + .dsf -> Legacy"), ResolveDreamShaderDecompileFormat(EFormat::Auto, TEXT("X/MF.DSF")) == EFormat::Legacy);
	TestTrue(TEXT("Auto + .dss -> Dss"), ResolveDreamShaderDecompileFormat(EFormat::Auto, TEXT("X/M.dss")) == EFormat::Dss);
	TestTrue(TEXT("Auto + .dsi -> Dss"), ResolveDreamShaderDecompileFormat(EFormat::Auto, TEXT("X/MI.dsi")) == EFormat::Dss);
	TestTrue(TEXT("Auto + nothing -> Dss"), ResolveDreamShaderDecompileFormat(EFormat::Auto, FString()) == EFormat::Dss);
	TestTrue(TEXT("Dss stays Dss"), ResolveDreamShaderDecompileFormat(EFormat::Dss, TEXT("X/M.dsm")) == EFormat::Dss);
	TestTrue(TEXT("Legacy stays Legacy"), ResolveDreamShaderDecompileFormat(EFormat::Legacy, TEXT("X/M.dss")) == EFormat::Legacy);

	EFormat Parsed = EFormat::Auto;
	TestTrue(TEXT("`DSS` parses"), TryParseDreamShaderDecompileFormat(TEXT("DSS"), Parsed) && Parsed == EFormat::Dss);
	TestTrue(TEXT("`legacy` parses"), TryParseDreamShaderDecompileFormat(TEXT("legacy"), Parsed) && Parsed == EFormat::Legacy);
	TestTrue(TEXT("` auto ` parses"), TryParseDreamShaderDecompileFormat(TEXT(" auto "), Parsed) && Parsed == EFormat::Auto);
	Parsed = EFormat::Legacy;
	TestFalse(TEXT("`hlsl` does not"), TryParseDreamShaderDecompileFormat(TEXT("hlsl"), Parsed));
	TestTrue(TEXT("and leaves the format untouched"), Parsed == EFormat::Legacy);
	TestTrue(TEXT("the spelling reads back"), FString(LexDreamShaderDecompileFormat(EFormat::Dss)).Equals(TEXT("dss")));

	// Records keep code, severity, span and the fallback file.
	FResult Result;
	UE::DreamShader::Lang::FLangDiagnostic Diagnostic;
	Diagnostic.Code = TEXT("DSH9084");
	Diagnostic.Severity = UE::DreamShader::Lang::ELangSeverity::Warning;
	Diagnostic.Message = FText::FromString(TEXT("an input is unconnected"));
	Diagnostic.Span.Line = 7;
	Diagnostic.Span.Column = 3;
	Diagnostic.Span.Length = 5;
	Result.Diagnostics.Add(Diagnostic);

	TArray<::UE::DreamShader::Editor::Compiler::FLang2DiagnosticRecord> Records;
	BuildDreamShaderDecompileDiagnosticRecords(Result, TEXT("C:/Fallback/M.dss"), Records);
	TestEqual(TEXT("one record per diagnostic"), Records.Num(), 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
