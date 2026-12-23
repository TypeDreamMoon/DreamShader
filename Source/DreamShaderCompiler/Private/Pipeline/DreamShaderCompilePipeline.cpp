// Copyright (c) 2026 TypeDreamMoon. All rights reserved.
//
// The compile pipeline. Implements DreamShaderCompilePipeline.h: RunDreamShaderLang2Pipeline, the one entry every
// compile goes through, ResolveDreamShaderSourceProducts, which runs its front half without emitting, and the thin
// CompileDreamShaderLang2File.
//
// The shape of the run, and who owns each step:
//
//   read            this file        FFileHelper::LoadFileToString                         DSH8290
//   preprocess      DreamShaderLang  PreprocessDreamShaderSource, dialect by file kind     DSH8291
//   parse           front end        ParseDreamShaderLang, front end by file kind (Auto)
//   catalog         emitter          GetDreamShaderBuiltinCatalog (cached reflection)
//   bind            binder           BindDreamShaderLang (+ this module's include resolver)
//   lower           IR builder       BuildDreamShaderIR, stamping source paths project-relative (B5)
//   passes          IR               RunDreamShaderIRPasses
//   validate        IR               ValidateDreamShaderIR
//   emit            emitter          EmitDreamShaderIRProduct, once per product, in dependency order
//
// One pipeline for every compilable kind since the compiler relocation: `.dss`, `.dsi` and `.dsp` take the
// 2.0 front end, `.dsm` and `.dsf` the legacy one, and a `.dsh` included by any of them is parsed declaration by
// declaration.
//
// Two stages cross between sources, each beside the `.dsi` parent stage it is modelled on
// (Pipeline/DreamShaderPipelineReferences.h): a `.dsp` resolves its materials and shader files before the bind, and a
// `.dss` resolves the pipelines its UE.DreamPassBuffer nodes read after the lower. What each resolved joins the build key. The parser's Auto front end makes that choice from the path; this file makes the matching choice of
// preprocessor dialect, here and in the include resolver, and everything after the parse is one chain.
//
// Two things this file deliberately does NOT do, both of which look like omissions until you look at what does them:
//
//   * It does not broadcast OnDreamShaderSourceGenerated or drain the RaiseGenerationWarning collector. The compiler
//     service does both, around the whole run, for the outermost compile only (DreamShaderCompilerService.cpp).
//     Doing it here as well would fire the event twice for every compile, and the Browser model rebuilds its view
//     on every broadcast.
//   * It does not check the source hash itself. FIREmitContext carries bForce and the emitter owns
//     IsGeneratedAssetSourceCurrent per product, because only the emitter knows which asset a product resolves to.
//     The hash IS computed here -- the emitter cannot, it never sees the text. What the emitter decided comes back
//     as an Info on the product's span (DSH8237 for a current hash, DSH8209 for another editor owning the write), and
//     WordDreamShaderPipelineReport words that product's result line from it in the 1.x words, so a skip never reads
//     as `Generated`.

#include "DreamShaderCompilePipeline.h"

#include "Pipeline/DreamShaderCompilePipelineInternal.h"
// A 1.x texture default's `Class'...'` shell, judged for every declaration as the 1.x parser judged it.
#include "Pipeline/DreamShaderLegacyTextureDefaults.h"

// CompileDreamShaderSourceFile, which CompileDreamShaderLang2File is a spelling of.
#include "DreamShaderCompilerServiceInternal.h"
#include "DreamShaderDatabase.h"

// `.dsi`: parent resolution through the product index, and the parameter schema's two producers.
#include "DreamShaderInstanceSchema.h"
// `.dsp`: its materials and shader files before the bind; `.dss`: the pipelines its UE.DreamPassBuffer nodes read.
#include "Pipeline/DreamShaderPipelineReferences.h"
#include "DreamShaderProductIndex.h"
#include "IR/IRInstanceSchema.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectGlobals.h"

#include "DreamShaderBuiltinCatalog.h"
#include "DreamShaderCompilerDiagnostics.h"
#include "DreamShaderCompilerIncludes.h"

// FIREmitContext, EmitDreamShaderIRProduct; ResolveIRProductObjectPath for product resolution.
#include "DreamShaderIREmitter.h"
#include "Emitter/DreamShaderIRAssets.h"
// MakeDreamPassExportTargetPath: the render targets a PassPipeline product keeps beside it.
#include "Emitter/DreamShaderIREmitterPassPipeline.h"
// WordDreamShaderPipelineReport: a built pipeline's render targets, one `Generated` line each.
#include "DreamPassPipeline.h"
#include "Engine/TextureRenderTarget2D.h"
// The IR builder, passes and validator.
#include "IR/IRBuilder.h"
#include "IR/IRPasses.h"
#include "IR/IRValidator.h"

#include "DreamShaderDefineResolution.h"
#include "DreamShaderModule.h"
#include "DreamShaderSourceFileUtils.h"
#include "Pipeline/DreamShaderPackageAssets.h"
#include "DreamShaderPreprocessor.h"
#include "DreamShaderSettings.h"
#include "Lang/LangDiagnosticSuppression.h"
#include "Lang/LangParser.h"
#include "DreamShaderGenerationProgress.h"
#include "DreamShaderGeneratedAssets.h"
#include "Semantic/LangBound.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"

#define LOCTEXT_NAMESPACE "DreamShader.Pipeline"

namespace UE::DreamShader::Editor::Compiler
{
	// No namespace-scope `using namespace` in this file: the compiler module builds as one unity blob, and a directive
	// here would reach every later `Editor::Compiler` block of every other file in it.
	// The function bodies that call into the front end and the IR open the two namespaces locally instead.

	bool IsDreamShaderLang2Source(const FString& SourceFilePath)
	{
		// A `.dsh` is compiled only as part of the source that includes it -- handing one to this pipeline directly would
		// produce no product at all -- except a package's asset header, which is compiled as the wrappers of the material
		// functions it asks for (Pipeline/DreamShaderPackageAssets.h). This is the one place it is decided.
		switch (Lang::GetLangFileKindFromPath(SourceFilePath))
		{
		case Lang::ELangFileKind::Dss:
		case Lang::ELangFileKind::Dsi:
		case Lang::ELangFileKind::Dsp:
		case Lang::ELangFileKind::Dsm:
		case Lang::ELangFileKind::Dsf:
			return true;

		case Lang::ELangFileKind::Dsh:
			return ::UE::DreamShader::Editor::Private::FDreamShaderSourceFileUtils::IsPackageAssetHeader(SourceFilePath);

		case Lang::ELangFileKind::Unknown:
			return false;
		}

		return false;
	}

	UE::DreamShader::EDreamShaderPreprocessDialect GetDreamShaderPreprocessDialectForFile(const FString& FilePath)
	{
		switch (Lang::GetLangFileKindFromPath(FilePath))
		{
		case Lang::ELangFileKind::Dsm:
		case Lang::ELangFileKind::Dsf:
			return UE::DreamShader::EDreamShaderPreprocessDialect::Legacy;

		case Lang::ELangFileKind::Dsh:
			// Both languages' opaque-body triggers: the front end decides per declaration which one a header uses.
			return UE::DreamShader::EDreamShaderPreprocessDialect::Mixed;

		case Lang::ELangFileKind::Dsp:
			// Lang2, and its `hlsl { }` blocks are opaque: their `#if` is the shader compiler's.
			return UE::DreamShader::EDreamShaderPreprocessDialect::Pipeline;

		case Lang::ELangFileKind::Dss:
		case Lang::ELangFileKind::Dsi:
		case Lang::ELangFileKind::Unknown:
			return UE::DreamShader::EDreamShaderPreprocessDialect::Lang2;
		}

		return UE::DreamShader::EDreamShaderPreprocessDialect::Lang2;
	}

	namespace
	{
		/** The 1.x `// Begin/End DreamShader source:` wrapper, for the build-key digest only. */
		FString MakeDigestBlock(const FString& FilePath, const FString& Text)
		{
			// The project-relative path, as the asset's DreamShader.SourceFile stamp spells it. 1.x hashed the absolute
			// one, so the key of every asset changed with the folder the project was checked out to, and a second
			// checkout -- a build machine, a teammate -- regenerated everything it had been given (DSK4).
			const FString KeyPath = UE::DreamShader::Editor::Private::MakeProjectRelativeSourcePath(FilePath);
			FString Block;
			Block += FString::Printf(TEXT("// Begin DreamShader source: %s\n"), *KeyPath); /* I18N-EXEMPT: build-key material, never displayed */
			Block += Text;
			Block += FString::Printf(TEXT("\n// End DreamShader source: %s\n\n"), *KeyPath); /* I18N-EXEMPT: build-key material, never displayed */
			return Block;
		}

		/**
		 * Counts line terminators the way FString::ParseIntoArrayLines splits on them.
		 *
		 * A copy of the 1.x CountSourceLineTerminators, which was file-static in
		 * DreamShaderMaterialGeneratorSourceLoading.cpp. It is eight lines and it guards a cross-module invariant that
		 * nothing else notices when it breaks (see the ensureMsgf below), so duplicating it beat not checking.
		 */
		int32 CountSourceLineTerminators(const FString& InText)
		{
			int32 Count = 0;
			for (int32 Index = 0; Index < InText.Len(); ++Index)
			{
				const TCHAR Character = InText[Index];
				if (Character == TCHAR('\n'))
				{
					++Count;
				}
				else if (Character == TCHAR('\r'))
				{
					++Count;
					if (Index + 1 < InText.Len() && InText[Index + 1] == TCHAR('\n'))
					{
						++Index;
					}
				}
			}

			return Count;
		}

		/**
		 * True when the user pressed Cancel on the slow-task dialog.
		 *
		 * Reads the automation override first, so a test can exercise the cancel path -- FSlowTask::ShouldCancel is
		 * gated on GIsSlowTask, which only a real dialog sets. The override's storage lives in this module
		 * (DreamShaderGenerationProgress.cpp), so a test in the editor module arms the copy this reads.
		 */
		bool IsPipelineCancelled(const FScopedSlowTask& SlowTask)
		{
			if (const Private::FDreamShaderGenerationCancelPredicate& Override = Private::GetDreamShaderGenerationCancelOverride())
			{
				return Override();
			}

			return SlowTask.ShouldCancel();
		}

		IR::EIRBackend ResolveDefaultBackend()
		{
			if (const UDreamShaderSettings* Settings = GetDefault<UDreamShaderSettings>())
			{
				switch (Settings->DefaultBackend)
				{
				case EDreamShaderDefaultBackend::Instance:   return IR::EIRBackend::ThinCustom;
				case EDreamShaderDefaultBackend::ThinCustom: return IR::EIRBackend::ThinCustom;
				default:                                     return IR::EIRBackend::Graph;
				}
			}

			return IR::EIRBackend::Graph;
		}

		/**
		 * The order products must be emitted in: a product another product calls comes first.
		 *
		 * The edge is Prop::LocalFunction -- the property the IR builder writes on a FunctionCall node that targets an
		 * exported function of the SAME file, holding that function's product index. The emitter binds a
		 * MaterialFunctionCall against the live UMaterialFunction asset, reading its pins off the object, so a caller
		 * emitted first binds against last build's interface -- the same failure
		 * FDreamShaderDependencyGraphService::SortByDependencyOrder exists to prevent between files, one level down.
		 *
		 * Returns false on a cycle, naming the products involved.
		 */
		bool ComputeProductEmitOrder(const IR::FIRModule& Module, TArray<int32>& OutOrder, TArray<int32>& OutCycle)
		{
			const int32 ProductCount = Module.Products.Num();

			TArray<TSet<int32>> Dependencies;
			Dependencies.SetNum(ProductCount);
			for (int32 ProductIndex = 0; ProductIndex < ProductCount; ++ProductIndex)
			{
				for (const IR::FIRNode& Node : Module.Products[ProductIndex].Graph.Nodes)
				{
					if (Node.Op != IR::EIROp::FunctionCall)
					{
						continue;
					}

					const IR::FIRProperty* Local = Node.FindProperty(IR::Prop::LocalFunction);
					if (!Local || Local->Value.Kind != IR::EIRPropertyKind::Int)
					{
						continue;
					}

					const int32 Target = static_cast<int32>(Local->Value.I);
					if (Target >= 0 && Target < ProductCount && Target != ProductIndex)
					{
						Dependencies[ProductIndex].Add(Target);
					}
				}
			}

			// Kahn, taking products in declaration order among the ready ones, so the emit order is stable run to run
			// and a diff of two logs is readable.
			TArray<int32> RemainingCount;
			RemainingCount.SetNum(ProductCount);
			for (int32 ProductIndex = 0; ProductIndex < ProductCount; ++ProductIndex)
			{
				RemainingCount[ProductIndex] = Dependencies[ProductIndex].Num();
			}

			OutOrder.Reset();
			OutOrder.Reserve(ProductCount);

			TArray<bool> Emitted;
			Emitted.Init(false, ProductCount);

			bool bProgress = true;
			while (OutOrder.Num() < ProductCount && bProgress)
			{
				bProgress = false;
				for (int32 ProductIndex = 0; ProductIndex < ProductCount; ++ProductIndex)
				{
					if (Emitted[ProductIndex] || RemainingCount[ProductIndex] > 0)
					{
						continue;
					}

					Emitted[ProductIndex] = true;
					OutOrder.Add(ProductIndex);
					bProgress = true;

					for (int32 Dependent = 0; Dependent < ProductCount; ++Dependent)
					{
						if (!Emitted[Dependent] && Dependencies[Dependent].Contains(ProductIndex))
						{
							--RemainingCount[Dependent];
						}
					}
				}
			}

			if (OutOrder.Num() == ProductCount)
			{
				return true;
			}

			OutCycle.Reset();
			for (int32 ProductIndex = 0; ProductIndex < ProductCount; ++ProductIndex)
			{
				if (!Emitted[ProductIndex])
				{
					OutCycle.Add(ProductIndex);
				}
			}
			return false;
		}

		FText DescribeProducts(const IR::FIRModule& Module, const TArray<int32>& Indices)
		{
			TArray<FString> Names;
			for (const int32 Index : Indices)
			{
				if (Module.Products.IsValidIndex(Index))
				{
					Names.Add(Module.Products[Index].Name);
				}
			}
			return FText::FromString(FString::Join(Names, TEXT(", ")));
		}

		/** What the emit did with a product it did not fail. */
		enum class EDreamShaderLang2EmitOutcome : uint8
		{
			/** The graph was rebuilt and the asset saved. */
			Built,
			/** The stamped source hash matched and bForce was not set: DSH8237. */
			SkippedSourceCurrent,
			/** Another editor owns writing this project's generated assets: DSH8209. */
			DeferredToWriteOwner,
			/** NoGeneration, and the compile did not name the source: DSH8277. The asset on disk stands. */
			SkippedNoGeneration,
			/** The same, and there is no asset on disk: DSH8278. */
			SkippedNoGenerationMissing,
		};

		/**
		 * What the emit did with one product, read back from the Info the emitter records for a skip.
		 *
		 * EmitDreamShaderIRProduct answers true for a build and for both kinds of skip, and its frozen signature
		 * carries nothing else, so the Info IS the record: DSH8237 for a current source hash, DSH8209 for a deferral,
		 * each raised once at the product's own declaration span (DreamShaderIREmitter.cpp, CheckRebuildPreconditions).
		 * Code and span are matched together: codes are the stable half of a diagnostic, and no two products of one
		 * file share a declaration, so one product's skip is never read as another's. The codes are only compared
		 * here, never raised; .skill/gen-diagnostics.ps1 attributes a code to its raise site.
		 */
		EDreamShaderLang2EmitOutcome ClassifyLang2ProductEmitOutcome(const Lang::FLangDiagnosticSink& Diagnostics, const IR::FIRProduct& Product)
		{
			const Lang::FLangSpan& ProductSpan = Product.Source.Span;
			for (const Lang::FLangDiagnostic& Diagnostic : Diagnostics.GetDiagnostics())
			{
				if (Diagnostic.Severity != Lang::ELangSeverity::Info
					|| Diagnostic.Span.Offset != ProductSpan.Offset
					|| Diagnostic.Span.Length != ProductSpan.Length
					|| Diagnostic.Span.Line != ProductSpan.Line
					|| Diagnostic.Span.Column != ProductSpan.Column)
				{
					continue;
				}

				if (Diagnostic.Code.Equals(TEXT("DSH8237"), ESearchCase::CaseSensitive))
				{
					return EDreamShaderLang2EmitOutcome::SkippedSourceCurrent;
				}
				if (Diagnostic.Code.Equals(TEXT("DSH8209"), ESearchCase::CaseSensitive))
				{
					return EDreamShaderLang2EmitOutcome::DeferredToWriteOwner;
				}
			}

			return EDreamShaderLang2EmitOutcome::Built;
		}

		/**
		 * The same question asked of a whole run: a NoGeneration product the run left alone is recorded on the run itself,
		 * because the pipeline skips it before the emitter is reached, and a diagnostic the source disabled could not carry it.
		 */
		EDreamShaderLang2EmitOutcome ClassifyLang2ProductEmitOutcome(const FDreamShaderLang2PipelineResult& Run, const int32 ProductIndex)
		{
			if (Run.NoGenerationMissingProducts.Contains(ProductIndex))
			{
				return EDreamShaderLang2EmitOutcome::SkippedNoGenerationMissing;
			}
			if (Run.NoGenerationProducts.Contains(ProductIndex))
			{
				return EDreamShaderLang2EmitOutcome::SkippedNoGeneration;
			}
			return Run.IR.IsValid() && Run.IR->Products.IsValidIndex(ProductIndex)
				? ClassifyLang2ProductEmitOutcome(Run.Diagnostics, Run.IR->Products[ProductIndex])
				: EDreamShaderLang2EmitOutcome::Built;
		}

		/** The asset at ObjectPath, loaded if it is only on disk, or null; never a load of a package that does not exist. */
		template <typename AssetType>
		AssetType* FindOrLoadDreamShaderPipelineAsset(const FString& ObjectPath)
		{
			if (AssetType* Found = FindObject<AssetType>(nullptr, *ObjectPath))
			{
				return Found;
			}
			return FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(ObjectPath))
				? LoadObject<AssetType>(nullptr, *ObjectPath)
				: nullptr;
		}

		/** How far RunDreamShaderPipelineStages goes. */
		enum class EDreamShaderPipelineStop : uint8
		{
			/** Front end, bind and IR build: ResolveDreamShaderSourceProducts. Nothing after the builder runs. */
			AfterLower,
			/** Plus the passes and the validator: `check`, a run with bEmitAssets false. */
			AfterValidate,
			/** The whole run. */
			AfterEmit,
		};

		bool RunDreamShaderPipelineStages(
			const FString& InSourceFilePath,
			const FDreamShaderLang2PipelineOptions& Options,
			EDreamShaderPipelineStop Stop,
			bool bShowProgress,
			FDreamShaderLang2PipelineResult& OutResult,
			const FString& RequiredParentObjectPath = FString());

		/** How many instances deep a Parent chain may go before the pipeline calls it a runaway (DSH8265). */
		constexpr int32 DreamShaderInstanceChainLimit = 16;

		/** The `.dsi` sources whose parent is being resolved right now, outermost first: the cycle and depth guard. */
		TArray<FString>& GetDreamShaderInstanceParentChain()
		{
			static TArray<FString> Chain;
			return Chain;
		}

		/**
		 * The `.dsi` half of a run, between the parse and the bind: resolve the
		 * Parent, build the schema the binder checks the overrides against -- from the parent source's IR when a
		 * DreamShader source builds it (producer A), else from the loaded asset (producer B) -- and, in an emitting run,
		 * compile a missing or stale DreamShader parent first. Fills OutResult.ParentObjectPath and ParentSchema; every
		 * failure is a diagnostic.
		 */
		void ResolveDreamShaderInstanceParentForPipeline(
			const Lang::FModule& Module,
			const FString& SourceFilePath,
			const bool bCompileStaleParent,
			const bool bCheckDivergenceOnHashSkip,
			FDreamShaderLang2PipelineResult& OutResult)
		{
			using namespace ::UE::DreamShader::Lang;

			const FPragmaDecl* InstancePragma = nullptr;
			for (const FDeclPtr& Decl : Module.Declarations)
			{
				if (Decl && Decl->Kind == ENodeKind::PragmaDecl && static_cast<const FPragmaDecl&>(*Decl).PragmaKind == EPragmaKind::Instance)
				{
					InstancePragma = static_cast<const FPragmaDecl*>(Decl.Get());
					break;
				}
			}

			// No pragma, or no Parent: the binder reports it (DSH7250, DSH7252), and there is nothing to resolve.
			const FPragmaArgument* ParentArgument = InstancePragma ? InstancePragma->Find(TEXT("Parent")) : nullptr;
			if (!ParentArgument || ParentArgument->Value.TrimStartAndEnd().IsEmpty())
			{
				return;
			}

			TArray<FString>& Chain = GetDreamShaderInstanceParentChain();
			if (Chain.ContainsByPredicate([&SourceFilePath](const FString& Link) { return Link.Equals(SourceFilePath, ESearchCase::IgnoreCase); }))
			{
				OutResult.Diagnostics.Error(TEXT("DSH8263"), ParentArgument->Span, FText::Format(
					LOCTEXT("InstanceChainCycle", "'{0}' is its own ancestor: following Parent from it comes back to it ({1})."),
					FText::FromString(FPaths::GetCleanFilename(SourceFilePath)),
					FText::FromString(FString::Join(Chain, TEXT(" -> ")))));
				return;
			}
			if (Chain.Num() >= DreamShaderInstanceChainLimit)
			{
				OutResult.Diagnostics.Error(TEXT("DSH8265"), ParentArgument->Span, FText::Format(
					LOCTEXT("InstanceChainTooDeep", "The Parent chain above '{0}' is more than {1} instances deep; a chain that long is almost always a mistake in a Parent key."),
					FText::FromString(FPaths::GetCleanFilename(SourceFilePath)),
					FText::AsNumber(DreamShaderInstanceChainLimit)));
				return;
			}

			FString ParentObjectPath;
			FString ParentSourceFile;
			if (!ResolveInstanceParent(SourceFilePath, ParentArgument->Value, ParentArgument->Span, ParentObjectPath, ParentSourceFile, OutResult.Diagnostics))
			{
				return;
			}
			OutResult.ParentObjectPath = ParentObjectPath;

			TUniquePtr<IR::FIRParameterSchema> Schema = MakeUnique<IR::FIRParameterSchema>();
			if (!ParentSourceFile.IsEmpty())
			{
				// Producer A: visit the whole parent chain once. An emitting run builds stale ancestors from the
				// root down, even when an intermediate instance's own source key is current. Retain that same run
				// for the schema instead of lowering the chain again before every conditional parent compile.
				FDreamShaderLang2PipelineResult ParentRun;
				Chain.Add(SourceFilePath);
				bool bParentLowered = false;
				FDreamShaderError ParentError;
				if (bCompileStaleParent)
				{
					bParentLowered = CompileDreamShaderSourceFile(
						ParentSourceFile, /*bForce*/ false, ::UE::DreamShader::EThinCustomPersistence::Materialized,
						ParentError, &ParentRun, ParentObjectPath, /*bIncludeNoGeneration*/ false,
						bCheckDivergenceOnHashSkip);
				}
				else
				{
					FDreamShaderLang2PipelineOptions ParentOptions;
					ParentOptions.bEmitAssets = false;
					bParentLowered = RunDreamShaderPipelineStages(ParentSourceFile, ParentOptions, EDreamShaderPipelineStop::AfterValidate, /*bShowProgress*/ false, ParentRun);
				}
				Chain.Pop(DREAMSHADER_ALLOW_SHRINKING_NO);
				if (!bParentLowered && bCompileStaleParent)
				{
					OutResult.Diagnostics.Error(TEXT("DSH8260"), ParentArgument->Span, FText::Format(
						LOCTEXT("ParentCompileFailed", "The parent source '{0}' failed to compile, so this instance has no parent to build against. {1}"),
						FText::FromString(FPaths::GetCleanFilename(ParentSourceFile)),
						FText::FromString(ParentError.Message)));
					return;
				}

				int32 ParentProductIndex = INDEX_NONE;
				if (bParentLowered && ParentRun.IR.IsValid())
				{
					for (int32 ProductIndex = 0; ProductIndex < ParentRun.IR->Products.Num(); ++ProductIndex)
					{
						FString PackageName;
						FString ObjectPath;
						FString LeafName;
						FDreamShaderError DestinationError;
						if (ResolveIRProductObjectPath(ParentRun.IR->Products[ProductIndex], ParentRun.SourceFilePath, PackageName, ObjectPath, LeafName, DestinationError)
							&& ObjectPath.Equals(ParentObjectPath, ESearchCase::IgnoreCase))
						{
							ParentProductIndex = ProductIndex;
							break;
						}
					}
				}

				if (ParentProductIndex == INDEX_NONE)
				{
					OutResult.Diagnostics.Error(TEXT("DSH8260"), ParentArgument->Span, FText::Format(
						LOCTEXT("ParentSourceDoesNotBuild", "The parent '{0}' comes from '{1}', which does not compile, so the parameters this instance overrides cannot be checked; compile that source to see why."),
						FText::FromString(ParentObjectPath),
						FText::FromString(FPaths::GetCleanFilename(ParentSourceFile))));
					return;
				}

				// A NoGeneration parent is not rebuilt for its instances; they are built against the asset that is there,
				// which is what they will be parented to, and not against a source the asset may be behind.
				UMaterialInterface* const NoGenerationParent = ParentRun.IR->Products[ParentProductIndex].bNoGeneration
					? FindOrLoadDreamShaderPipelineAsset<UMaterialInterface>(ParentObjectPath)
					: nullptr;
				if (ParentRun.IR->Products[ParentProductIndex].bNoGeneration && !NoGenerationParent && bCompileStaleParent)
				{
					OutResult.Diagnostics.Error(TEXT("DSH8279"), ParentArgument->Span, FText::Format(
						LOCTEXT("NoGenerationParentMissing", "The parent '{0}' comes from '{1}', which marks it NoGeneration, and it has never been built, so there is nothing to build this instance against. Compile '{1}' by name once: Compile in the Material Content Browser, or `compile -Source`."),
						FText::FromString(ParentObjectPath),
						FText::FromString(FPaths::GetCleanFilename(ParentRun.SourceFilePath))));
					return;
				}
				if (NoGenerationParent)
				{
					BuildParameterSchemaFromAsset(NoGenerationParent, *Schema);
				}
				else
				{
					IR::BuildParameterSchemaFromIR(*ParentRun.IR, ParentProductIndex, ParentRun.Bound.Get(), *Schema);
				}
				Schema->ParentObjectPath = ParentObjectPath;

				// Keep the informational notice specific to a parent that was actually built. Current parents
				// and a second editor's deferred writes do not claim that an asset was regenerated.
				if (bCompileStaleParent
					&& ClassifyLang2ProductEmitOutcome(ParentRun, ParentProductIndex) == EDreamShaderLang2EmitOutcome::Built)
				{
					OutResult.Diagnostics.Info(TEXT("DSH8264"), ParentArgument->Span, FText::Format(
						LOCTEXT("ParentCompiledFirst", "'{0}' was missing or older than its source, so '{1}' was compiled first."),
						FText::FromString(ParentObjectPath),
						FText::FromString(FPaths::GetCleanFilename(ParentRun.SourceFilePath))));
				}
			}
			else if (UMaterialInterface* ParentAsset = LoadObject<UMaterialInterface>(nullptr, *ParentObjectPath))
			{
				// Producer B: a parent no source under the roots builds, read off the loaded asset.
				BuildParameterSchemaFromAsset(ParentAsset, *Schema);
			}

			OutResult.ParentSchema = MoveTemp(Schema);
		}

		/**
		 * The run itself, shared by RunDreamShaderLang2Pipeline and ResolveDreamShaderSourceProducts so that both
		 * compute the build key -- and pick the front end, the dialect and the product destinations -- with exactly the
		 * same code (R0 handoff #8: "share it, do not copy it").
		 *
		 * bShowProgress opens the slow-task dialog and honours Cancel. Product resolution passes false: the Material
		 * Content Browser resolves every source it lists, and a dialog per row would flash, while the cancel override a
		 * test arms is meant for a compile, not for a status query.
		 */
		bool RunDreamShaderPipelineStages(
			const FString& InSourceFilePath,
			const FDreamShaderLang2PipelineOptions& Options,
			const EDreamShaderPipelineStop Stop,
			const bool bShowProgress,
			FDreamShaderLang2PipelineResult& OutResult,
			const FString& RequiredParentObjectPath)
		{
			using namespace ::UE::DreamShader::Lang;
			using namespace ::UE::DreamShader::IR;

			const FString SourceFilePath = UE::DreamShader::NormalizeSourceFilePath(InSourceFilePath);
			OutResult.SourceFilePath = SourceFilePath;

			// The sink is given the file it is about. ValidateDreamShaderIR stamps every diagnostic it raises with the
			// sink's own path (it has no other way to know one), so a default-constructed sink would produce validator
			// errors that belong to no file.
			OutResult.Diagnostics = FLangDiagnosticSink(SourceFilePath);

			// An empty span: the failures below are about the file, not about a position in it, and a fabricated span
			// would put a squiggle on a line that has nothing to do with the problem.
			const FLangSpan FileSpan;

			if (!IsDreamShaderLang2Source(SourceFilePath))
			{
				OutResult.Diagnostics.Error(TEXT("DSH8296"), FileSpan, FText::Format(
					LOCTEXT("NotACompilableSource", "'{0}' is not a source the compiler builds on its own; it builds '.dss', '.dsi', '.dsp', '.dsm' and '.dsf' files, and a '.dsh' header only through the source that includes it, unless it is a package's asset header."),
					FText::FromString(SourceFilePath)));
				return false;
			}

			// Six frames: read, parse, bind, lower, validate, emit. The cancel button matters because the emit half can
			// take minutes once shader compilation starts behind it.
			TUniquePtr<FScopedSlowTask> SlowTask;
			if (bShowProgress)
			{
				SlowTask = MakeUnique<FScopedSlowTask>(
					6.0f,
					FText::Format(
						LOCTEXT("CompilingLang2Source", "Compiling DreamShader source '{0}'..."),
						FText::FromString(FPaths::GetCleanFilename(SourceFilePath))));
				if (!IsRunningCommandlet())
				{
					SlowTask->MakeDialogDelayed(0.35f, /*bShowCancelButton*/ true);
				}
			}

			// Answers true when the run must stop because the user cancelled; a run without a dialog never cancels.
			auto EnterFrameAndCheckCancel = [&SlowTask](const FText& FrameText) -> bool
			{
				if (!SlowTask.IsValid())
				{
					return false;
				}
				SlowTask->EnterProgressFrame(1.0f, FrameText);
				return IsPipelineCancelled(*SlowTask);
			};
			auto IsCancelledNow = [&SlowTask]() -> bool
			{
				return SlowTask.IsValid() && IsPipelineCancelled(*SlowTask);
			};
			auto ReportCancelled = [&OutResult, &FileSpan, &SourceFilePath]() -> bool
			{
				OutResult.bCancelled = true;
				OutResult.Diagnostics.Error(TEXT("DSH8298"), FileSpan, FText::Format(
					LOCTEXT("CompileCancelled", "Compiling '{0}' was cancelled; nothing was written."),
					FText::FromString(FPaths::GetCleanFilename(SourceFilePath))));
				return false;
			};

			// ------------------------------------------------------------------------------ read

			if (EnterFrameAndCheckCancel(FText::Format(
				LOCTEXT("Lang2Reading", "Reading '{0}'..."),
				FText::FromString(FPaths::GetCleanFilename(SourceFilePath)))))
			{
				return ReportCancelled();
			}

			FString RawText;
			if (!FFileHelper::LoadFileToString(RawText, *SourceFilePath))
			{
				OutResult.Diagnostics.Error(TEXT("DSH8290"), FileSpan, FText::Format(
					LOCTEXT("SourceUnreadable", "'{0}' could not be read."),
					FText::FromString(SourceFilePath)));
				return false;
			}

			// Resolved ONCE for the whole compile and handed down by reference: one table for one compile is what makes
			// the touched set coherent and the build key provable. A provider delegate that answered differently between
			// the source and one of its headers would otherwise produce an asset whose halves were compiled against
			// different define sets, with nothing downstream able to tell.
			OutResult.Defines = MakeUnique<UE::DreamShader::FDreamShaderDefineTable>(UE::DreamShader::ResolveDreamShaderDefines());

			// A package's asset header (see IsDreamShaderLang2Source): its requests are collected here, and the `.dss` of
			// their wrappers takes the header's place for every later stage under a path beside it, so its `#include` of
			// the header resolves. The products still name the header as their source.
			FString UnitPath = SourceFilePath;
			if (GetLangFileKindFromPath(SourceFilePath) == ELangFileKind::Dsh)
			{
				FString UnitText;
				if (!BuildDreamShaderPackageAssetUnit(SourceFilePath, RawText, *OutResult.Defines, UnitText, OutResult.Diagnostics))
				{
					return false;
				}
				RawText = MoveTemp(UnitText);
				UnitPath = GetDreamShaderPackageAssetUnitPath(SourceFilePath);
			}

			// The warnings and errors the source disables (`#pragma disable_warning(...)`, `// disable_error DSH...`; see
			// Lang/LangDiagnosticSuppression.h), in force from here to the end of the run on every sink it raises into. An
			// asset header's lists are the header's, not those of the unit that stands in for it.
			FLangDiagnosticSuppressionScope Suppression(UnitPath, RawText);
			Suppression.AddRootFile(SourceFilePath);
			for (const FLangDisabledDiagnostics::FMalformed& Malformed : Suppression.GetRootLists().Malformed)
			{
				FLangSpan MalformedSpan;
				MalformedSpan.Offset = Malformed.Offset;
				MalformedSpan.Length = FMath::Max(1, Malformed.Length);
				MalformedSpan.Line = Malformed.Line;
				MalformedSpan.Column = Malformed.Column;
				OutResult.Diagnostics.Warning(TEXT("DSH7236"), MalformedSpan, Malformed.Text.IsEmpty()
					? LOCTEXT("DisableListEmpty", "A 'disable_warning' or 'disable_error' list names no code, and disables nothing; write the codes after it, such as 'DSH7224'.")
					: FText::Format(
						LOCTEXT("DisableListMalformed", "'{0}' is not a diagnostic code, and was ignored; a 'disable_warning' or 'disable_error' list takes codes such as 'DSH7224'."),
						FText::FromString(Malformed.Text)));
			}

			UE::DreamShader::FDreamShaderPreprocessResult PreprocessResult;
			UE::DreamShader::FDreamShaderTextError PreprocessError;
			if (!UE::DreamShader::PreprocessDreamShaderSource(
				RawText,
				UnitPath,
				*OutResult.Defines,
				PreprocessResult,
				PreprocessError,
				GetDreamShaderPreprocessDialectForFile(UnitPath)))
			{
				OutResult.Diagnostics.Error(TEXT("DSH8291"), FileSpan, FText::Format(
					LOCTEXT("SourcePreprocessFailed", "'{0}' failed conditional compilation: {1}: {2}"),
					FText::FromString(SourceFilePath),
					FText::FromString(PreprocessError.Code),
					PreprocessError.Message));
				return false;
			}

			// The same cross-module check the 1.x loader made, for the same reason: break line-count conservation and
			// nothing FAILS -- every diagnostic below the first directive simply points at the wrong line, in every
			// conditional source, and the bug is misattributed to the diagnostics mapper for a long time. ensureMsgf
			// rather than checkf because the damage is misreported positions, not a bad asset, and this runs inside an
			// artist's open editor.
			{
				const int32 Before = CountSourceLineTerminators(RawText);
				const int32 After = CountSourceLineTerminators(PreprocessResult.Text);
				ensureMsgf(
					Before == After,
					TEXT("DreamShader preprocessor changed the line count of '%s' (%d -> %d). Directive and elided ")
					TEXT("lines must be emitted as empty lines, never removed."),
					*SourceFilePath,
					Before + 1,
					After + 1);
			}

			OutResult.TouchedDefines = PreprocessResult.TouchedDefines;
			OutResult.bSourceHadPreprocessorDirectives = PreprocessResult.bHadDirectives;

			// --------------------------------------------------------------------------- parse

			if (EnterFrameAndCheckCancel(FText::Format(
				LOCTEXT("Lang2Parsing", "Parsing '{0}'..."),
				FText::FromString(FPaths::GetCleanFilename(SourceFilePath)))))
			{
				return ReportCancelled();
			}

			OutResult.Source = MakeUnique<FLangSourceText>(UnitPath, PreprocessResult.Text);

			// Auto: the front end follows the file kind -- legacy for `.dsm` / `.dsf`, 2.0 for `.dss` / `.dsi` -- the same
			// decision GetDreamShaderPreprocessDialectForFile made above for the preprocessor (A4).
			FLangParseOptions ParseOptions;
			ParseOptions.Frontend = ELangFrontend::Auto;

			FLangParseResult ParseResult = ParseDreamShaderLang(*OutResult.Source, ParseOptions);
			const bool bParsed = ParseResult.Succeeded();
			OutResult.Module = MoveTemp(ParseResult.Module);
			OutResult.Diagnostics.Append(MoveTemp(ParseResult.Diagnostics));
			if (!bParsed)
			{
				// The tree is kept even here -- a language service wants navigation on a broken file most of all, and
				// `index` reads OutResult.Module without caring that the compile failed.
				return false;
			}

			// 1.x refused a texture default whose shell names the wrong class while it parsed, read or not (DSH1043,
			// DSH1044). ParseResult.Legacy points into the module, which OutResult now owns.
			if (ParseResult.Legacy.IsValid() && OutResult.Module.IsValid()
				&& !ValidateDreamShaderLegacyTextureDefaults(*OutResult.Module, *ParseResult.Legacy, OutResult.Diagnostics))
			{
				return false;
			}

			// `TextureObjectParameter T = <asset>` has the dimension of its asset, which only a host that can load one knows.
			if (ParseResult.Legacy.IsValid() && OutResult.Module.IsValid())
			{
				ResolveDreamShaderLegacyTextureTypes(*OutResult.Module, *ParseResult.Legacy);
			}

			// ------------------------------------------------------------------ instance parent (.dsi)

			const bool bIsInstanceSource = GetLangFileKindFromPath(SourceFilePath) == ELangFileKind::Dsi;
			if (bIsInstanceSource)
			{
				ResolveDreamShaderInstanceParentForPipeline(
					*OutResult.Module, SourceFilePath, Stop == EDreamShaderPipelineStop::AfterEmit,
					Options.bCheckDivergenceOnHashSkip, OutResult);
				if (OutResult.Diagnostics.HasErrors())
				{
					return false;
				}
			}

			// ------------------------------------------------------------- pipeline references (.dsp)

			// The `.dsi` parent stage's sibling: every material and shader file the passes name, resolved and read before the
			// bind checks the passes against them. A material missing or older than its source is compiled first, in an
			// emitting run only. What was resolved joins the build key below.
			const bool bIsPipelineSource = GetLangFileKindFromPath(SourceFilePath) == ELangFileKind::Dsp;
			FString PipelineReferenceKeyText;
			if (bIsPipelineSource)
			{
				OutResult.PipelineReferences = MakeUnique<FPipelineReferences>();
				ResolveDreamShaderPipelineReferencesForPipeline(
					*OutResult.Module,
					*OutResult.Source,
					SourceFilePath,
					Stop == EDreamShaderPipelineStop::AfterEmit,
					*OutResult.PipelineReferences,
					PipelineReferenceKeyText,
					OutResult.Diagnostics);
				if (OutResult.Diagnostics.HasErrors())
				{
					return false;
				}
			}

			// ---------------------------------------------------------------------------- bind

			if (EnterFrameAndCheckCancel(FText::Format(
				LOCTEXT("Lang2Binding", "Resolving names in '{0}'..."),
				FText::FromString(FPaths::GetCleanFilename(SourceFilePath)))))
			{
				return ReportCancelled();
			}

			const FBuiltinCatalog& Catalog = GetDreamShaderBuiltinCatalog();
			if (Catalog.IsEmpty())
			{
				OutResult.Diagnostics.Error(TEXT("DSH8297"), FileSpan, LOCTEXT("CatalogEmpty",
					"The builtin expression catalog came back empty, so nothing that names a 'UE.*' node can be bound. Reflection found no UMaterialExpression classes, which normally means the Engine module is not loaded."));
				return false;
			}

			OutResult.Includes = MakeUnique<FDreamShaderIncludeResolver>(*OutResult.Defines);

			FBindOptions BindOptions;
			BindOptions.Catalog = &Catalog;
			BindOptions.IncludeResolver = OutResult.Includes->MakeBinderResolver();
			BindOptions.DefaultBackend = ResolveDefaultBackend();
			// `.dsi` only: what the binder checks the overrides against (null: shape checks only, DSH7263).
			BindOptions.ParentSchema = OutResult.ParentSchema.Get();
			BindOptions.ParentObjectPath = OutResult.ParentObjectPath;
			// `.dsp` only: the materials, shader files and layers resolved above (null for every other kind).
			BindOptions.PipelineReferences = OutResult.PipelineReferences.Get();
			// `@generate` means something in a package's header only (DSH7234 anywhere else).
			BindOptions.IsGenerateAllowedInFile = [](const FString& File)
			{
				return UE::DreamShader::IsPackageFilePath(File);
			};

			FLangBindResult BindResult = BindDreamShaderLang(*OutResult.Module, BindOptions);
			const bool bBound = BindResult.Succeeded();
			OutResult.Bound = MoveTemp(BindResult.Bound);
			OutResult.Diagnostics.Append(MoveTemp(BindResult.Diagnostics));

			// Recorded whether or not the bind succeeded: a compile that failed still read those headers, and the watcher
			// needs to know which files to rebuild this one from when they change.
			OutResult.IncludePaths = OutResult.Includes->GetResolvedIncludePaths();
			for (const TPair<FString, FString>& Pair : OutResult.Includes->GetTouchedDefines())
			{
				if (!OutResult.TouchedDefines.Contains(Pair.Key))
				{
					OutResult.TouchedDefines.Add(Pair.Key, Pair.Value);
				}
			}
			OutResult.bSourceHadPreprocessorDirectives |= OutResult.Includes->AnyIncludeHadDirectives();

			// Substrate sugar S4: a material whose Substrate mode is not Legacy builds another graph in a Substrate
			// project, so `DS_SUBSTRATE` belongs to its build key as surely as if the text had read it in an `#if`.
			bool bSubstrateEnabled = false;
			if (const FDreamShaderDefineEntry* SubstrateDefine = OutResult.Defines.IsValid() ? OutResult.Defines->Find(FString(TEXT("DS_SUBSTRATE"))) : nullptr)
			{
				bSubstrateEnabled = FCString::Atoi(*SubstrateDefine->Value) != 0;
				bool bAnyModeReadsIt = false;
				if (OutResult.Bound.IsValid())
				{
					for (const FBoundProduct& BoundProduct : OutResult.Bound->Products)
					{
						bAnyModeReadsIt = bAnyModeReadsIt || BoundProduct.SubstrateMode != EIRSubstrateMode::Legacy;
					}
				}
				if (bAnyModeReadsIt && !OutResult.TouchedDefines.Contains(FString(TEXT("DS_SUBSTRATE"))))
				{
					OutResult.TouchedDefines.Add(FString(TEXT("DS_SUBSTRATE")), SubstrateDefine->Value);
				}
			}

			// The build key covers the headers' CONTENT, not merely their paths: editing a `.dsh` must invalidate every
			// asset built from a source that includes it, and the source's own text does not change when the header
			// does. Headers first, then the file, matching the order the 1.x inliner emitted them in.
			//
			// Kept past this block: a `.dss` that reads a pipeline's buffers folds what it checked into the key after the
			// lower, where those reads are first known.
			FString BuildKeyDigestText;
			{
				BuildKeyDigestText = OutResult.Includes->GetIncludedSourceDigestText();
				BuildKeyDigestText += MakeDigestBlock(SourceFilePath, PreprocessResult.Text);
				if (bIsInstanceSource)
				{
					// The resolved parent is part of an instance's build key -- a bare-name Parent can re-resolve with no text
					// change. The full schema is not; inherited vector channels join the key after lowering below.
					BuildKeyDigestText += FString::Printf(TEXT("Parent=%s\n"), *OutResult.ParentObjectPath); /* I18N-EXEMPT: build-key material, never displayed */
				}
				if (bIsPipelineSource)
				{
					// The referenced materials' paths, build keys and checked facts, the snapshot inputs of every shader file,
					// and the layer table: a `.dsp` whose text did not change still has to rebuild when any of them moves.
					BuildKeyDigestText += PipelineReferenceKeyText;
				}
				OutResult.SourceHash = Private::BuildSourceHash(BuildKeyDigestText, OutResult.TouchedDefines);
				OutResult.LegacySourceHash = Private::BuildLegacySourceHash(BuildKeyDigestText, OutResult.TouchedDefines);
			}

			if (!bBound)
			{
				return false;
			}

			// --------------------------------------------------------------------------- lower

			if (EnterFrameAndCheckCancel(FText::Format(
				LOCTEXT("Lang2Lowering", "Lowering '{0}' to IR..."),
				FText::FromString(FPaths::GetCleanFilename(SourceFilePath)))))
			{
				return ReportCancelled();
			}

			FIRBuildOptions BuildOptions;
			// The SAME catalog the bind ran against. FBoundModule keys reflected calls and material attributes by
			// catalog INDEX and does not carry the table, so the builder has to be handed it or every `UE.*` call
			// lowers to DSH4352.
			BuildOptions.Catalog = &Catalog;
			// Debt B5: every FIRSourceRef::File and every `// Begin/End DreamShader source:` marker in Custom node code
			// names the file project-relative, so neither the node code (and with it the shader keys) nor
			// DreamShader.SourceSpans changes with the machine or the checkout. Diagnostics keep the absolute path.
			BuildOptions.StampSourcePath = [](const FString& File)
			{
				return Private::MakeProjectRelativeSourcePath(File);
			};
			BuildOptions.bSubstrateEnabled = bSubstrateEnabled;

			OutResult.IR = BuildDreamShaderIR(*OutResult.Bound, BuildOptions, OutResult.Diagnostics);
			if (bIsInstanceSource && OutResult.IR.IsValid())
			{
				for (FIRProduct& Product : OutResult.IR->Products)
				{
					if (Product.Kind == EIRProductKind::MaterialInstance && Product.Instance.ParentObjectPath.IsEmpty())
					{
						// FBoundInstance carries no resolved path of its own (SE report, contract change 1); the host fills it.
						Product.Instance.ParentObjectPath = OutResult.ParentObjectPath;
					}
				}
			}
			if (bIsPipelineSource && OutResult.IR.IsValid() && OutResult.PipelineReferences.IsValid())
			{
				// The emitter reads the payload alone: every resolved path goes into it.
				FillDreamShaderPipelinePayloadReferences(*OutResult.IR, *OutResult.PipelineReferences);
			}
			if (!OutResult.IR.IsValid() || OutResult.Diagnostics.HasErrors())
			{
				return false;
			}

			if (bIsInstanceSource)
			{
				// A narrow vector override materializes its unwritten channels from the parent into the
				// instance's four-channel value. Only those inherited values affect this build key: a
				// parent graph edit, unrelated parameter or overridden channel must not rebuild the child.
				FString InheritedChannelKey;
				for (const FIRProduct& Product : OutResult.IR->Products)
				{
					for (const FIRInstanceOverride& Override : Product.Instance.Overrides)
					{
						if (Override.Kind != EIRParameterKind::Vector || Override.Value.Kind != EIRPropertyKind::Float4)
						{
							continue;
						}
						const int32 Written = FMath::Clamp(Override.DeclaredType.GraphComponentCount(), 1, 4);
						for (int32 Channel = Written; Channel < 4; ++Channel)
						{
							// The engine stores Vector parameters as float. Nine significant digits preserve
							// that value exactly without invalidating on a sub-float source-value change.
							InheritedChannelKey += FString::Printf(TEXT("InheritedVector=%d:%s:%d:%.9g\n"), /* I18N-EXEMPT: build-key material */
								Override.ParameterName.Len(), *Override.ParameterName, Channel, static_cast<float>(Override.Value.V[Channel]));
						}
					}
				}
				if (!InheritedChannelKey.IsEmpty())
				{
					OutResult.SourceHash = Private::BuildSourceHash(BuildKeyDigestText + InheritedChannelKey, OutResult.TouchedDefines);
					OutResult.LegacySourceHash = Private::BuildLegacySourceHash(BuildKeyDigestText + InheritedChannelKey, OutResult.TouchedDefines);
				}
			}

			// ------------------------------------------------------------- pass buffer reads (.dss)

			// Before the AfterLower stop on purpose: product resolution has to compute the same key a build stamps, and the
			// pipelines a `.dss` reads are part of it. The references as written are kept first, for the product index.
			if (GetLangFileKindFromPath(SourceFilePath) == ELangFileKind::Dss)
			{
				CollectDreamShaderPassBufferPipelineReferences(*OutResult.IR, Catalog, OutResult.PassPipelineReferences);
				if (OutResult.PassPipelineReferences.Num() > 0)
				{
					FString PassBufferKeyText;
					ResolveDreamShaderPassBufferReads(
						*OutResult.IR,
						Catalog,
						*OutResult.Source,
						SourceFilePath,
						Stop == EDreamShaderPipelineStop::AfterEmit,
						PassBufferKeyText,
						OutResult.Diagnostics);
					if (!PassBufferKeyText.IsEmpty())
					{
						OutResult.SourceHash = Private::BuildSourceHash(BuildKeyDigestText + PassBufferKeyText, OutResult.TouchedDefines);
						OutResult.LegacySourceHash = Private::BuildLegacySourceHash(BuildKeyDigestText + PassBufferKeyText, OutResult.TouchedDefines);
					}
					if (OutResult.Diagnostics.HasErrors())
					{
						return false;
					}
				}
			}

			if (Stop == EDreamShaderPipelineStop::AfterLower)
			{
				OutResult.bSucceeded = true;
				return true;
			}

			FIRPassOptions PassOptions;
			RunDreamShaderIRPasses(*OutResult.IR, PassOptions, OutResult.Diagnostics);
			if (OutResult.Diagnostics.HasErrors())
			{
				return false;
			}

			// ------------------------------------------------------------------------ validate

			if (EnterFrameAndCheckCancel(FText::Format(
				LOCTEXT("Lang2Validating", "Validating the IR of '{0}'..."),
				FText::FromString(FPaths::GetCleanFilename(SourceFilePath)))))
			{
				return ReportCancelled();
			}

			if (!ValidateDreamShaderIR(*OutResult.IR, Catalog, OutResult.Diagnostics))
			{
				return false;
			}

			// A pair of exports in one source shares a stamp. Detect aliases before either export writes.
			if (OutResult.IR->Products.Num() > 1)
			{
				TSet<FName> Destinations;
				for (const FIRProduct& Product : OutResult.IR->Products)
				{
					FString PackageName, ObjectPath, LeafName;
					FDreamShaderError DestinationError;
					if (ResolveIRProductObjectPath(Product, SourceFilePath, PackageName, ObjectPath, LeafName, DestinationError))
					{
						bool bAlreadyClaimed = false;
						Destinations.Add(FName(*PackageName), &bAlreadyClaimed);
						if (bAlreadyClaimed)
						{
							OutResult.Diagnostics.Error(TEXT("DSH8281"), Product.Source.Span, FText::Format(
								LOCTEXT("DuplicateProductPath", "Two exports in '{0}' resolve to '{1}'. Give each export a different asset path."),
								FText::FromString(SourceFilePath), FText::FromString(PackageName)));
							return false;
						}
					}
				}
			}

			if (Stop == EDreamShaderPipelineStop::AfterValidate)
			{
				// `check`: everything the front end can say has been said, and nothing was written.
				OutResult.bSucceeded = true;
				return true;
			}

			if (!RequiredParentObjectPath.IsEmpty())
			{
				// The product index can outlive an included header's edit. Validate the requested parent
				// before emitting this file so an obsolete record cannot build its other products first.
				bool bHasParentProduct = false;
				for (const FIRProduct& Product : OutResult.IR->Products)
				{
					if (Product.Kind != EIRProductKind::Material && Product.Kind != EIRProductKind::MaterialInstance)
					{
						continue;
					}
					FString PackageName;
					FString ObjectPath;
					FString LeafName;
					FDreamShaderError DestinationError;
					if (ResolveIRProductObjectPath(Product, SourceFilePath, PackageName, ObjectPath, LeafName, DestinationError)
						&& ObjectPath.Equals(RequiredParentObjectPath, ESearchCase::IgnoreCase))
					{
						bHasParentProduct = true;
						break;
					}
				}
				if (!bHasParentProduct)
				{
					OutResult.Diagnostics.Error(TEXT("DSH8260"), FileSpan, FText::Format(
						LOCTEXT("RequiredParentProductMissing", "The parent source '{0}' no longer builds a material or instance at '{1}'; refresh its source reference."),
						FText::FromString(FPaths::GetCleanFilename(SourceFilePath)), FText::FromString(RequiredParentObjectPath)));
					return false;
				}
			}

			// ---------------------------------------------------------------------------- emit

			if (EnterFrameAndCheckCancel(FText::Format(
				LOCTEXT("Lang2Emitting", "Building the graph for '{0}'..."),
				FText::FromString(FPaths::GetCleanFilename(SourceFilePath)))))
			{
				return ReportCancelled();
			}

			TArray<int32> EmitOrder;
			TArray<int32> Cycle;
			if (!ComputeProductEmitOrder(*OutResult.IR, EmitOrder, Cycle))
			{
				OutResult.Diagnostics.Error(TEXT("DSH8299"), FileSpan, FText::Format(
					LOCTEXT("ProductCycle", "The exported functions {0} call one another in a cycle, so there is no order in which they can be built; an exported function may call another only in one direction."),
					DescribeProducts(*OutResult.IR, Cycle)));
				return false;
			}

			FIREmitContext EmitContext;
			EmitContext.Catalog = &Catalog;
			EmitContext.SourceFilePath = SourceFilePath;
			EmitContext.SourceHash = OutResult.SourceHash;
			EmitContext.LegacySourceHash = OutResult.LegacySourceHash;
			EmitContext.bForce = Options.bForce;
			EmitContext.bCheckDivergenceOnHashSkip = Options.bCheckDivergenceOnHashSkip;
			EmitContext.ThinCustomPersistence = Options.ThinCustomPersistence;
			// The emit asks too: a cancel that lands while a graph is torn down is rolled back there (DSH8298).
			EmitContext.IsCancelled = IsCancelledNow;

			for (const int32 ProductIndex : EmitOrder)
			{
				if (IsCancelledNow())
				{
					return ReportCancelled();
				}

				const FIRProduct& Product = OutResult.IR->Products[ProductIndex];

				// NoGeneration: only a compile that names the source builds the asset. Any other leaves it as it is on disk,
				// and a same-file caller emitted after it references that asset, through the table the emit below fills.
				if (Product.bNoGeneration && !Options.bIncludeNoGeneration)
				{
					FString PackageName;
					FString ObjectPath;
					FString LeafName;
					FDreamShaderError DestinationError;
					UObject* Existing = ResolveIRProductObjectPath(Product, SourceFilePath, PackageName, ObjectPath, LeafName, DestinationError)
						? FindOrLoadDreamShaderPipelineAsset<UObject>(ObjectPath)
						: nullptr;
					const FString DisplayPath = ObjectPath.IsEmpty() ? Product.Name : ObjectPath;

					OutResult.NoGenerationProducts.Add(ProductIndex);
					if (Existing)
					{
						OutResult.Diagnostics.Info(TEXT("DSH8277"), Product.Source.Span, FText::Format(
							LOCTEXT("NoGenerationLeftAlone", "'{0}' was left alone: '{1}' marks it NoGeneration, and only a compile that names the file builds it."),
							FText::FromString(DisplayPath),
							FText::FromString(FPaths::GetCleanFilename(SourceFilePath))));
					}
					else
					{
						OutResult.NoGenerationMissingProducts.Add(ProductIndex);
						OutResult.Diagnostics.Warning(TEXT("DSH8278"), Product.Source.Span, FText::Format(
							LOCTEXT("NoGenerationNeverBuilt", "'{0}' has never been built: '{1}' marks it NoGeneration, so only a compile that names the file builds it, and none has. Compile '{1}' by name once: Compile in the Material Content Browser, or `compile -Source`."),
							FText::FromString(DisplayPath),
							FText::FromString(FPaths::GetCleanFilename(SourceFilePath))));
					}

					const FString ExistingPath = Existing ? Existing->GetPathName() : FString();
					EmitContext.EmittedProductAssetPaths.Add(ProductIndex, ExistingPath);
					OutResult.ProductAssets.Add(Existing);
					OutResult.ProductAssetPaths.Add(Existing ? ExistingPath : DisplayPath);
					OutResult.ProductOrder.Add(ProductIndex);
					continue;
				}

				// A caller of a NoGeneration export that has no asset has nothing to call. Said here, by name, rather than
				// as the emitter's "not emitted yet", which would blame the product order.
				for (const FIRNode& Node : Product.Graph.Nodes)
				{
					const FIRProperty* LocalFunction = Node.FindProperty(Prop::LocalFunction);
					const int32 CalleeIndex = LocalFunction ? static_cast<int32>(LocalFunction->Value.I) : INDEX_NONE;
					if (CalleeIndex != INDEX_NONE && OutResult.NoGenerationMissingProducts.Contains(CalleeIndex))
					{
						OutResult.Diagnostics.Error(TEXT("DSH8279"), Product.Source.Span, FText::Format(
							LOCTEXT("NoGenerationCalleeMissing", "'{0}' calls '{1}', which '{2}' marks NoGeneration and which has never been built, so there is nothing to call. Compile '{2}' by name once: Compile in the Material Content Browser, or `compile -Source`."),
							FText::FromString(Product.Name),
							FText::FromString(OutResult.IR->Products[CalleeIndex].Name),
							FText::FromString(FPaths::GetCleanFilename(SourceFilePath))));
						return false;
					}
				}

				UObject* Asset = nullptr;
				if (!EmitDreamShaderIRProduct(*OutResult.IR, ProductIndex, EmitContext, Asset, OutResult.Diagnostics))
				{
					OutResult.bCancelled = OutResult.bCancelled || IsCancelledNow();
					return false;
				}

				const FString AssetPath = Asset ? Asset->GetPathName() : FString();

				// Filled AFTER each product and read by the next: a FunctionCall to a same-file export carries only the
				// product index, and the emitter turns that into a real asset reference by looking the index up here.
				// This is why the order above is not cosmetic.
				EmitContext.EmittedProductAssetPaths.Add(ProductIndex, AssetPath);

				OutResult.ProductAssets.Add(Asset);
				OutResult.ProductAssetPaths.Add(AssetPath);
				OutResult.ProductOrder.Add(ProductIndex);
			}

			OutResult.bSucceeded = true;
			return true;
		}
	}

	bool RunDreamShaderLang2Pipeline(
		const FString& InSourceFilePath,
		const FDreamShaderLang2PipelineOptions& Options,
		FDreamShaderLang2PipelineResult& OutResult)
	{
		return RunDreamShaderPipelineStages(
			InSourceFilePath,
			Options,
			Options.bEmitAssets ? EDreamShaderPipelineStop::AfterEmit : EDreamShaderPipelineStop::AfterValidate,
			/*bShowProgress*/ true,
			OutResult);
	}

	bool RunDreamShaderPipelineToIR(const FString& SourceFilePath, FDreamShaderLang2PipelineResult& OutResult)
	{
		FDreamShaderLang2PipelineOptions Options;
		Options.bEmitAssets = false;
		return RunDreamShaderPipelineStages(SourceFilePath, Options, EDreamShaderPipelineStop::AfterLower, /*bShowProgress*/ false, OutResult);
	}

	bool RunDreamShaderParentPipeline(
		const FString& SourceFilePath,
		const FDreamShaderLang2PipelineOptions& Options,
		const FString& RequiredParentObjectPath,
		FDreamShaderLang2PipelineResult& OutResult)
	{
		// Parent emission keeps the normal delayed progress dialog and cancellation checks.
		return RunDreamShaderPipelineStages(SourceFilePath, Options, EDreamShaderPipelineStop::AfterEmit,
			/*bShowProgress*/ true, OutResult, RequiredParentObjectPath);
	}

	bool ResolveDreamShaderProductDestination(
		const UE::DreamShader::IR::FIRProduct& Product,
		const FString& SourceFilePath,
		FString& OutPackageName,
		FString& OutObjectPath,
		FString& OutError)
	{
		FString AssetLeafName;
		FDreamShaderError DestinationError;
		if (ResolveIRProductObjectPath(Product, SourceFilePath, OutPackageName, OutObjectPath, AssetLeafName, DestinationError))
		{
			return true;
		}
		OutError = DestinationError.HasCode()
			? FString::Printf(TEXT("%s: %s"), *DestinationError.Code, *DestinationError.Message) /* I18N-EXEMPT: quotes an asset-layer message verbatim */
			: DestinationError.Message;
		return false;
	}

	bool ResolveDreamShaderSourceProducts(const FString& InSourceFilePath, FDreamShaderProductResolution& OutResult)
	{
		FDreamShaderLang2PipelineOptions Options;
		Options.bEmitAssets = false;

		// The run owns the parsed and bound modules and the IR; the resolution only copies facts out of it, so it
		// lives in this scope and dies here, in its load-bearing member order.
		FDreamShaderLang2PipelineResult Run;
		const bool bLowered = RunDreamShaderPipelineStages(InSourceFilePath, Options, EDreamShaderPipelineStop::AfterLower, /*bShowProgress*/ false, Run);

		OutResult.SourceFilePath = Run.SourceFilePath;
		OutResult.SourceHash = Run.SourceHash;
		OutResult.LegacySourceHash = Run.LegacySourceHash;
		OutResult.IncludePaths = Run.IncludePaths;
		OutResult.TouchedDefines = Run.TouchedDefines;
		OutResult.bSourceHadPreprocessorDirectives = Run.bSourceHadPreprocessorDirectives;
		OutResult.PassPipelineReferences = Run.PassPipelineReferences;
		OutResult.Products.Reset();

		bool bResolved = bLowered;
		if (bLowered && Run.IR.IsValid())
		{
			OutResult.Products.Reserve(Run.IR->Products.Num());
			for (int32 ProductIndex = 0; ProductIndex < Run.IR->Products.Num(); ++ProductIndex)
			{
				const IR::FIRProduct& Product = Run.IR->Products[ProductIndex];

				FDreamShaderResolvedProduct& Resolved = OutResult.Products.AddDefaulted_GetRef();
				Resolved.ProductIndex = ProductIndex;
				Resolved.Kind = Product.Kind;
				Resolved.Backend = Product.Backend;

				// The emitter's own destination rules (BuildDefinitionForIRProduct: the source-root default, `/// @name`,
				// the legacy Name=/Root= branch), so the path answered here is the path a compile writes.
				FString AssetLeafName;
				FDreamShaderError DestinationError;
				if (!ResolveIRProductObjectPath(Product, Run.SourceFilePath, Resolved.PackageName, Resolved.ObjectPath, AssetLeafName, DestinationError))
				{
					Run.Diagnostics.Error(TEXT("DSH8200"), Product.Source.Span, FText::Format(
						LOCTEXT("ResolveDestinationFailed", "'{0}' does not resolve to a valid asset path. {1}"),
						FText::FromString(Product.Name),
						FText::FromString(DestinationError.HasCode()
							? FString::Printf(TEXT("%s: %s"), *DestinationError.Code, *DestinationError.Message) /* I18N-EXEMPT: quotes an asset-layer message verbatim */
							: DestinationError.Message)));
					bResolved = false;
				}
				else if (Product.Kind == IR::EIRProductKind::PassPipeline)
				{
					// The emitter's own naming: a list of generated assets that left these out would un-ignore them.
					for (const IR::FIRPassBuffer& Buffer : Product.PassPipeline.Buffers)
					{
						if (Buffer.bExport && IsDreamPassExportableBufferFormat(Buffer.Format))
						{
							Resolved.ExportTargetObjectPaths.Add(MakeDreamPassExportTargetPath(Resolved.PackageName, AssetLeafName, Buffer.Name));
						}
					}
				}
			}
		}

		OutResult.Diagnostics = MoveTemp(Run.Diagnostics);
		return bResolved;
	}

	bool WordDreamShaderPipelineReport(
		const FDreamShaderLang2PipelineResult& Result,
		const bool bPipelineSucceeded,
		const TArray<FString>& ExtraWarnings,
		UE::DreamShader::FDreamShaderError& OutError)
	{
		using namespace ::UE::DreamShader::Lang;

		OutError.Reset();

		if (!bPipelineSucceeded)
		{
			if (!BuildLang2CompileError(Result.Diagnostics, Result.SourceFilePath, OutError))
			{
				// The source disabled the error that stopped the compile, and nothing after it said why. The one place a
				// disabled error is reported after all: a failure with no reason reads as a fault of the compiler.
				for (const FLangDiagnostic& Hidden : Result.Diagnostics.GetSuppressedDiagnostics())
				{
					if (Hidden.Severity == ELangSeverity::Error)
					{
						OutError.Code = Hidden.Code;
						OutError.Message = FString::Printf( /* I18N-EXEMPT: wire form, a quoted diagnostic and its note */
							TEXT("%s\n(The source disables %s, but the compile could not go on past it.)"),
							*FormatLang2DiagnosticWireLine(Hidden, Result.SourceFilePath),
							*Hidden.Code);
						return false;
					}
				}

				// A false return with no error in the sink is an internal fault, not a source problem: some stage
				// refused without saying why. Naming it as such beats reporting an empty message, which reads as a
				// success to every caller that only prints OutError. DSH9039 rather than an 829x: the 1.x convention
				// puts an invariant failure in DSH9xxx, and this one says nothing about the source it was given.
				//
				// Through FailWith, not by assigning OutError.Code: .skill/gen-diagnostics.ps1 finds raise sites by the
				// literal-code shape, and a plain assignment is invisible to it.
				FailWith(OutError, TEXT("DSH9039"), FString::Printf( /* I18N-EXEMPT: internal invariant report */
					TEXT("%s: DSH9039: the DreamShader 2.0 pipeline failed without raising a diagnostic."),
					*Result.SourceFilePath));
			}
			return false;
		}

		// The success message is the 1.x shape on purpose, one line per product: `.skill/dsc.ps1` greps
		// `Generated <Kind> <ObjectPath> from <Source>.` to list the assets a run WROTE, and the bridge logs the message
		// verbatim. So only a product that was actually built says Generated; one the emitter skipped says what the 1.x
		// generator said for the same skip, word for word.
		TArray<FString> Lines;
		for (int32 Slot = 0; Slot < Result.ProductOrder.Num(); ++Slot)
		{
			const int32 ProductIndex = Result.ProductOrder[Slot];
			const IR::FIRProduct* Product = Result.IR.IsValid() && Result.IR->Products.IsValidIndex(ProductIndex)
				? &Result.IR->Products[ProductIndex]
				: nullptr;
			const FString& AssetPath = Result.ProductAssetPaths[Slot];

			const EDreamShaderLang2EmitOutcome Outcome = ClassifyLang2ProductEmitOutcome(Result, ProductIndex);
			switch (Outcome)
			{
			case EDreamShaderLang2EmitOutcome::SkippedNoGeneration:
				Lines.Add(FString::Printf( /* I18N-EXEMPT: wire form, beside the hash-skip line */
					TEXT("Skipped %s from %s; the source marks it NoGeneration, and only a compile that names the source builds it."),
					*AssetPath,
					*Result.SourceFilePath));
				break;

			case EDreamShaderLang2EmitOutcome::SkippedNoGenerationMissing:
				Lines.Add(FString::Printf( /* I18N-EXEMPT: wire form, beside the hash-skip line */
					TEXT("Skipped %s from %s; the source marks it NoGeneration, and it has never been built."),
					*AssetPath,
					*Result.SourceFilePath));
				break;

			case EDreamShaderLang2EmitOutcome::SkippedSourceCurrent:
				// The 1.x hash skip (the Graph and ThinCustom paths of the 1.x generator).
				Lines.Add(FString::Printf( /* I18N-EXEMPT: wire form, mirrors the 1.x hash-skip line */
					TEXT("Skipped %s from %s; source hash is unchanged (build key %s)."),
					*AssetPath,
					*Result.SourceFilePath,
					*Result.SourceHash));
				break;

			case EDreamShaderLang2EmitOutcome::DeferredToWriteOwner:
				// The 1.x deferral, as ShouldDeferPersistedAssetToWriteOwner writes it (DreamShaderAssetFactory.cpp) and
				// Docs/tools/bridge.md quotes it.
				Lines.Add(FString::Printf( /* I18N-EXEMPT: wire form, mirrors the 1.x write-owner line */
					TEXT("Skipped %s; another editor owns this project's DreamShader bridge, and only that one writes generated assets to disk."),
					*AssetPath));
				break;

			case EDreamShaderLang2EmitOutcome::Built:
				Lines.Add(FString::Printf( /* I18N-EXEMPT: wire form, parsed by dsc.ps1 */
					TEXT("Generated %s %s from %s."),
					Product ? LexToString(Product->Kind) : TEXT("Asset"),
					*AssetPath,
					*Result.SourceFilePath));
				// A pipeline's build also makes or reuses the render target of every exported buffer, saved beside it in the
				// same save (Emitter/DreamShaderIREmitterPassPipeline.cpp): one line each, in the same shape, so dsc.ps1 counts
				// them among the assets the run wrote and -CleanNew can remove them. `RenderTarget`, one word of letters, is
				// what dsc.ps1's pattern takes for a kind.
				if (const UDreamPassPipeline* Pipeline = Cast<UDreamPassPipeline>(Result.ProductAssets.IsValidIndex(Slot) ? Result.ProductAssets[Slot].Get() : nullptr))
				{
					for (const TPair<FName, TObjectPtr<UTextureRenderTarget2D>>& Export : Pipeline->ExportTargets)
					{
						if (const UTextureRenderTarget2D* Target = Export.Value.Get())
						{
							Lines.Add(FString::Printf( /* I18N-EXEMPT: wire form, parsed by dsc.ps1 */
								TEXT("Generated RenderTarget %s from %s."),
								*Target->GetPathName(),
								*Result.SourceFilePath));
						}
					}
				}
				break;
			}
		}

		if (Lines.IsEmpty())
		{
			Lines.Add(FString::Printf( /* I18N-EXEMPT: deferred codegen or compatibility path */
				TEXT("Compiled %s; it declares no material and no exported function, so no asset was written."),
				*Result.SourceFilePath));
		}

		// Warnings ride under the same `Warnings:` header the 1.x generator used, so the bridge, the extension and
		// dsc.ps1 all keep parsing one shape: the run's own warning diagnostics, then what RaiseGenerationWarning
		// collected (DSH8155, DSH9011, DSH9012). They are NOT also logged here: every caller logs the message, and the
		// collector already logged its lines when they were raised.
		TArray<FString> Warnings;
		for (const FLangDiagnostic& Diagnostic : Result.Diagnostics.GetDiagnostics())
		{
			if (Diagnostic.Severity == ELangSeverity::Warning)
			{
				Warnings.AddUnique(FormatLang2DiagnosticWireLine(Diagnostic, Result.SourceFilePath));
			}
		}
		for (const FString& Warning : ExtraWarnings)
		{
			Warnings.AddUnique(Warning);
		}

		OutError.Message = FString::Join(Lines, TEXT("\n"));
		if (!Warnings.IsEmpty())
		{
			OutError.Message += TEXT("\nWarnings:\n"); /* I18N-EXEMPT: deferred codegen or compatibility path */
			OutError.Message += FString::Join(Warnings, TEXT("\n"));
		}

		return true;
	}

	// ------------------------------------------------------------------------------ symbol index

	void GetDreamShaderSymbolIndexKey(const FString& SourceFilePath, FString& OutRoot, FString& OutRelativePath)
	{
		FString RootName = TEXT("External");
		FString Relative = FPaths::GetCleanFilename(SourceFilePath);
		if (const UE::DreamShader::FDreamShaderSourceRoot* Root = UE::DreamShader::FindSourceRootForFile(SourceFilePath))
		{
			RootName = Root->DisplayName.IsEmpty() ? FString(TEXT("Project")) : Root->DisplayName;
			FString Candidate = SourceFilePath;
			// The trailing slash is what MakePathRelativeTo needs to read the base as a directory.
			const FString RootWithSlash = Root->Directory + TEXT("/");
			if (FPaths::MakePathRelativeTo(Candidate, *RootWithSlash))
			{
				Relative = Candidate;
			}
		}
		Relative.ReplaceInline(TEXT("\\"), TEXT("/"));
		OutRoot = RootName;
		OutRelativePath = Relative;
	}

	FString GetDreamShaderSymbolIndexFilePath(const FString& SourceFilePath, const FString& OutputDirectory)
	{
		FString Root;
		FString Relative;
		GetDreamShaderSymbolIndexKey(SourceFilePath, Root, Relative);
		return FPaths::Combine(OutputDirectory, Root, Relative + TEXT(".index.json"));
	}

	bool WriteDreamShaderSymbolIndex(
		const FString& SourceFilePath,
		const UE::DreamShader::Lang::FBoundModule& Bound,
		const FString& OutputDirectory,
		FString& OutIndexPath,
		FString& OutError)
	{
		const FString Json = UE::DreamShader::Lang::BuildDreamShaderSymbolIndexJson(Bound);

		if (OutputDirectory.IsEmpty())
		{
			// The project's shader.db. Not from an automation run: its fixtures are not the project's sources, and a row
			// for one would outlive the fixture.
			if (GIsAutomationTesting)
			{
				return true;
			}
			FString Root;
			FString Relative;
			GetDreamShaderSymbolIndexKey(SourceFilePath, Root, Relative);
			const FString DatabasePath = ::UE::DreamShader::GetShaderDatabaseFilePath();
			OutIndexPath = FString::Printf(TEXT("%s (source_index %s:%s)"), *DatabasePath, *Root, *Relative);
			// An unchanged index is not written: a commit wakes every reader watching the database.
			if (!FScopedDreamShaderSourceIndexBatch::Update(DatabasePath, Root, Relative, Json))
			{
				OutError = FString::Printf(TEXT("could not write '%s'"), *OutIndexPath); /* I18N-EXEMPT: wrapped by the caller's coded diagnostic */
				return false;
			}
			return true;
		}

		OutIndexPath = GetDreamShaderSymbolIndexFilePath(SourceFilePath, OutputDirectory);
		FString Existing;
		if (FFileHelper::LoadFileToString(Existing, *OutIndexPath) && Existing.Equals(Json, ESearchCase::CaseSensitive))
		{
			return true;
		}

		const FString Directory = FPaths::GetPath(OutIndexPath);
		if (!Directory.IsEmpty() && !IFileManager::Get().MakeDirectory(*Directory, true))
		{
			OutError = FString::Printf(TEXT("could not create directory '%s'"), *Directory); /* I18N-EXEMPT: wrapped by the caller's coded diagnostic */
			return false;
		}
		if (!FFileHelper::SaveStringToFile(Json, *OutIndexPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			OutError = FString::Printf(TEXT("could not write '%s'"), *OutIndexPath); /* I18N-EXEMPT: wrapped by the caller's coded diagnostic */
			return false;
		}
		return true;
	}

	bool CompileDreamShaderLang2File(const FString& SourceFilePath, const bool bForce, UE::DreamShader::FDreamShaderError& OutError)
	{
		// The service's compile, notice and warnings included: every compile route ends in one routine.
		return CompileDreamShaderSourceFile(SourceFilePath, bForce, ::UE::DreamShader::EThinCustomPersistence::Materialized, OutError);
	}
}

#undef LOCTEXT_NAMESPACE
