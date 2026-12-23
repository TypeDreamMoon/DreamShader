#include "DreamShaderGeneratedAssets.h"

#include "DreamShaderGeneratedAssetDigest.h"
#include "DreamShaderMaterialInstance.h"
#include "DreamShaderModule.h"
// BuildDreamShaderDefineKeyFragment: the sorted fold of the touched-define set into the build key.
#include "DreamShaderPreprocessor.h"
#include "DreamShaderSettings.h"

#include "Interfaces/IPluginManager.h"
#include "DreamShaderVersionCompat.h"

// CheckGeneratedAssetNotDiverged: a pipeline's divergence refusal names where its answers are.
#include "DreamPassPipeline.h"

#include "FileHelpers.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

namespace UE::DreamShader::Editor::Private
{
	namespace
	{
		FString GetSourceMetadataValue(UObject* Asset, const TCHAR* Key)
		{
			if (!Asset)
			{
				return FString();
			}

			UPackage* Package = Asset->GetOutermost();
			if (!Package)
			{
				return FString();
			}

#if DREAMSHADER_UE_VERSION_AT_LEAST(5, 6)
			return Package->GetMetaData().GetValue(Asset, Key);
#else
			if (UMetaData* MetaData = Package->GetMetaData())
			{
				return MetaData->GetValue(Asset, Key);
			}
			return FString();
#endif
		}

		void SetSourceMetadataValue(UObject* Asset, const TCHAR* Key, const FString& Value)
		{
			if (!Asset)
			{
				return;
			}

			UPackage* Package = Asset->GetOutermost();
			if (!Package)
			{
				return;
			}

#if DREAMSHADER_UE_VERSION_AT_LEAST(5, 6)
			Package->GetMetaData().SetValue(Asset, Key, *Value);
#else
			if (UMetaData* MetaData = Package->GetMetaData())
			{
				MetaData->SetValue(Asset, Key, *Value);
			}
#endif
		}

		void RemoveSourceMetadataValue(UObject* Asset, const TCHAR* Key)
		{
			if (!Asset)
			{
				return;
			}

			UPackage* Package = Asset->GetOutermost();
			if (!Package)
			{
				return;
			}

#if DREAMSHADER_UE_VERSION_AT_LEAST(5, 6)
			Package->GetMetaData().RemoveValue(Asset, Key);
#else
			if (UMetaData* MetaData = Package->GetMetaData())
			{
				MetaData->RemoveValue(Asset, Key);
			}
#endif
		}

	}

	namespace
	{
		/** The pseudo-root a stamp with no root token is relative to. Never written: see MakeProjectRelativeSourcePath. */
		const TCHAR* const ProjectRootToken = TEXT("Project");

		FString GetProjectDirectoryForStamps()
		{
			FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			FPaths::NormalizeDirectoryName(ProjectDir);
			return ProjectDir;
		}

		/** How a stamp names a DreamShader source root: `Game` for the project's, `Plugin.<Name>` for a plugin's. */
		FString MakeSourceRootToken(const UE::DreamShader::FDreamShaderSourceRoot& Root)
		{
			return Root.bIsProjectRoot ? FString(TEXT("Game")) : FString(TEXT("Plugin.")) + Root.PluginName;
		}

		/**
		 * Splits `<Token>:<Path>`. A token is longer than one character and holds no slash, so a drive letter
		 * (`C:/...`) is never read as one.
		 */
		bool SplitStampRootToken(const FString& Stamp, FString& OutToken, FString& OutPath)
		{
			int32 Colon = INDEX_NONE;
			if (!Stamp.FindChar(TEXT(':'), Colon) || Colon < 2)
			{
				return false;
			}
			const FString Token = Stamp.Left(Colon);
			if (Token.Contains(TEXT("/")) || Token.Contains(TEXT("\\")))
			{
				return false;
			}
			OutToken = Token;
			OutPath = Stamp.Mid(Colon + 1);
			return true;
		}
	}

	// The machine-independent spelling of a source path. Stamped into asset metadata, into a ThinCustom
	// instance, into a pipeline and into a Custom node's `// Begin DreamShader source:` markers, so a checkout
	// on a different machine (or a moved project directory) records the same identity, and no generated asset
	// carries the drive and the user directory of the machine that built it.
	//
	//   inside the project                 `Plugins/X/DShader/M.dss`  relative to the project directory, the
	//                                      Project pseudo-root (no token: the spelling every stamp had before)
	//   outside it, in a DreamShader root  `Plugin.X:Materials/M.dss`, `Game:M.dss`
	//   outside every root as well         `M.dss`, the file name alone
	//
	// The project comes first, not the source root: every stamp written before this read that way, and a stamp
	// that changed spelling would read as a moved source and rebuild every generated asset once.
	//
	// Exported since the compiler relocation (DreamShaderGeneratedAssets.h): the pipeline stamps the IR with the same spelling.
	// The outside-the-project test is explicit, because FPaths::MakePathRelativeTo answers a `../`-relative
	// path for anything on the project's drive -- the machine-dependent spelling this exists to avoid -- and
	// only gives up across drives.
	FString MakeProjectRelativeSourcePath(const FString& SourceFilePath)
	{
		FString Path = UE::DreamShader::NormalizeSourceFilePath(SourceFilePath);
		if (Path.IsEmpty())
		{
			return Path;
		}

		// UE standard filenames can be relative to the executable when the project lives
		// under the engine root. Compare like paths before choosing the portable spelling.
		Path = FPaths::ConvertRelativePathToFull(Path);
		const FString ProjectDir = GetProjectDirectoryForStamps();
		if (!ProjectDir.IsEmpty() && FPaths::IsUnderDirectory(Path, ProjectDir))
		{
			FPaths::MakePathRelativeTo(Path, *(ProjectDir + TEXT("/")));
			return Path;
		}

		// A project plugin kept outside the project directory (AdditionalPluginDirectories), say.
		if (const UE::DreamShader::FDreamShaderSourceRoot* Root = UE::DreamShader::FindSourceRootForFile(Path))
		{
			FString RootRelative = Path;
			if (FPaths::MakePathRelativeTo(RootRelative, *(Root->Directory + TEXT("/"))) && !RootRelative.StartsWith(TEXT("..")))
			{
				return MakeSourceRootToken(*Root) + TEXT(":") + RootRelative;
			}
		}

		// Nothing about the location is portable, and a path relative to the project would still spell out
		// the directories above it.
		return FPaths::GetCleanFilename(Path);
	}

	FString ResolveStampedSourcePath(const FString& StampedPath)
	{
		if (StampedPath.IsEmpty())
		{
			return FString();
		}

		FString Token;
		FString RootRelative;
		const bool bHasToken = SplitStampRootToken(StampedPath, Token, RootRelative);
		if (bHasToken && !Token.Equals(ProjectRootToken, ESearchCase::IgnoreCase))
		{
			for (const UE::DreamShader::FDreamShaderSourceRoot& Root : UE::DreamShader::GetSourceShaderRoots())
			{
				if (MakeSourceRootToken(Root).Equals(Token, ESearchCase::IgnoreCase))
				{
					return UE::DreamShader::NormalizeSourceFilePath(FPaths::Combine(Root.Directory, RootRelative));
				}
			}
			// A root this project does not have: nothing on this machine is that file.
			return FString();
		}

		// An absolute path is what an older DreamShader recorded for a source outside the project, and what a
		// ThinCustom instance recorded for every source: still read, so such an asset finds its source until its
		// next build rewrites the stamp (IsGeneratedAssetSourceCurrent).
		FString Path = bHasToken ? RootRelative : StampedPath;
		FPaths::NormalizeFilename(Path);
		const FString Original = NormalizeSourceFilePath(IsPortableSourceStamp(Path)
			? FPaths::Combine(GetProjectDirectoryForStamps(), Path) : Path);
		// Parse the old layout before consulting enabled plugins. Category directories such as
		// Marketplace may precede the plugin. Everything after the first source root is a filename.
		const FString Plugins = TEXT("/Plugins/");
		const int32 Boundary = Path.Find(Plugins, ESearchCase::IgnoreCase);
		const int32 Start = Path.StartsWith(TEXT("Plugins/")) ? Plugins.Len() - 1
			: (Boundary == INDEX_NONE ? INDEX_NONE : Boundary + Plugins.Len());
		if (Start == INDEX_NONE || FPaths::FileExists(Original))
		{
			return Original;
		}

		const FString UnderPlugins = Path.Mid(Start);
		int32 RootEnd = INDEX_NONE;
		int32 FileStart = INDEX_NONE;
		for (const TCHAR* Folder : { LegacySourceDirectoryName, PluginSourceDirectory })
		{
			const FString Marker = FString(TEXT("/")) + Folder + TEXT("/");
			const int32 Pos = UnderPlugins.Find(Marker, ESearchCase::IgnoreCase);
			if (Pos != INDEX_NONE && (RootEnd == INDEX_NONE || Pos < RootEnd))
			{
				RootEnd = Pos;
				FileStart = Pos + Marker.Len();
			}
		}
		if (RootEnd <= 0 || FileStart >= UnderPlugins.Len())
		{
			return Original;
		}

		const FString Owner = FPaths::GetCleanFilename(UnderPlugins.Left(RootEnd));
		const FString Relative = UnderPlugins.Mid(FileStart);
		if (Owner.IsEmpty() || Relative.Contains(TEXT("/../")) || Relative.StartsWith(TEXT("../")))
		{
			return Original;
		}
		for (const FDreamShaderSourceRoot& Root : GetSourceShaderRoots())
		{
			if (Root.PluginName.Equals(Owner, ESearchCase::IgnoreCase))
			{
				const FString Candidate = NormalizeSourceFilePath(Root.Directory / Relative);
				if (IsPathUnderSourceDirectory(Candidate, Root.Directory) && FPaths::FileExists(Candidate))
				{
					return Candidate;
				}
				break;
			}
		}
		return Original;
	}

	bool IsPortableSourceStamp(const FString& StampedPath)
	{
		return FPaths::IsRelative(StampedPath) && !StampedPath.StartsWith(TEXT("/")) && !StampedPath.StartsWith(TEXT("\\"))
			&& !StampedPath.StartsWith(TEXT("../")) && !StampedPath.StartsWith(TEXT("..\\"));
	}

	namespace
	{
		// Bump when a change to the generator makes previously generated assets wrong for their source.
		// A released plugin gets that for free from its version; this is what covers the window between
		// releases, where the version has not moved but the output has.
		// DSK2: component masks are now emitted in a form the material graph editor can round-trip
		// (see FCodeGraphBuilder::ApplyChannelMaskToValue). Assets stamped DSK1 can carry an inline mask
		// that the editor rewrites into a different output on the first Apply.
		// DSK3: the key now folds in the preprocessor defines the source read. A DSK2 stamp was computed
		// from post-cut text with no record of WHY it was cut, so an asset generated before this could
		// not be told apart from the same asset generated under a different define set.
		// DSK4: the source digest names each file by its project-relative path, not its absolute one, so the key no
		// longer depends on where the project is checked out; and 1.x sources build what 1.x built again (SelfContained,
		// TransformPosition's World destination, `7 / 2`), which an asset stamped DSK3 may not have.
		// DSK5: rebuild chained writes, casts and periodic/round math with corrected semantics.
		// DSK6: nested returns and parameter defaults changed lowering; invalidate earlier generated
		// graphs even when their source and the plugin release version are unchanged.
		// DSK7: dynamic conditional expressions now merge branch writes instead of applying both.
		constexpr const TCHAR* BuildKeyVersion = TEXT("DSK7");

		FString GetDreamShaderPluginVersion()
		{
			if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamShader")))
			{
				return Plugin->GetDescriptor().VersionName;
			}
			return TEXT("unknown"); // I18N-EXEMPT: build key material, never displayed
		}

		// The settings that change what a given source compiles INTO. Sorted, because a TMap's
		// iteration order is not something to hash.
		void AppendSettingsToBuildKey(FString& InOutKey)
		{
			const UDreamShaderSettings* Settings = GetDefault<UDreamShaderSettings>();
			if (!Settings)
			{
				return;
			}

			InOutKey += FString::Printf(TEXT("Backend=%d|"), static_cast<int32>(Settings->DefaultBackend));

			auto AppendMapping = [&InOutKey](const TCHAR* Label, const auto& Mapping)
			{
				TArray<FString> Entries;
				Entries.Reserve(Mapping.Num());
				for (const auto& Pair : Mapping)
				{
					Entries.Add(FString::Printf(TEXT("%s=%d"), *Pair.Key, static_cast<int32>(Pair.Value.GetValue())));
				}
				Entries.Sort();
				InOutKey += FString::Printf(TEXT("%s=%s|"), Label, *FString::Join(Entries, TEXT(";")));
			};

			AppendMapping(TEXT("ShadingModelMappings"), Settings->ShadingModelMappings);
			AppendMapping(TEXT("BlendModeMappings"), Settings->BlendModeMappings);
			AppendMapping(TEXT("MaterialDomainMappings"), Settings->MaterialDomainMappings);
		}
	}

	// The value stamped as DreamShader.SourceHash, and the whole of what the regeneration skip compares.
	//
	// It is a hash of the source IN THE CONTEXT THAT COMPILES IT, not of the source alone. Everything
	// folded in below is an input that changes what a given source produces, and leaving any of it out
	// makes the skip check answer "still current" about an asset that is not:
	//
	//   - the prepared source text, imports already inlined (so a changed .dsh or a called .dsf is
	//     covered transitively, and needs nothing else here);
	//   - the default backend, which decides whether a Shader block becomes a UMaterial or a thin
	//     instance -- the setting whose change used to need its own forced sweep to take effect;
	//   - the mapping tables, which decide what a Settings key resolves to;
	//   - the plugin version and a hand-bumped format tag, so upgrading the generator invalidates what
	//     the old generator wrote;
	//   - the engine version, because what is generable moves with it (Substrate, for one);
	//   - the preprocessor defines the source read, which is the one input the text CANNOT carry.
	//
	// That last one needs its own paragraph, because it is the only entry here that is invisible in
	// the hashed text. SourceText arrives post-cut: the branches a `#if` discarded are already gone,
	// so flipping a define changes the text and would be caught -- but flipping it BACK produces text
	// identical to what some earlier stamp hashed, and the asset on disk was generated under whichever
	// define set was live at the time. Without the defines in the key, "the text is the same" is not
	// the same claim as "the asset is current", and the difference is a silently stale asset.
	//
	// Only the defines the preprocessor actually READ are folded in, not the whole table, and that is
	// exact rather than approximate. Preprocessing is deterministic and reads a define only to
	// evaluate a condition; the position of the k-th condition depends only on the results of the k-1
	// before it. So if every value in the touched set is unchanged, the evaluated conditions and their
	// results are unchanged, and the output text is byte-identical. A define named only inside a dead
	// branch is correctly absent: it cannot affect the output until the condition that killed the
	// branch changes, and THAT condition's defines are in the set. A name read while undefined is in
	// the set too, under a sentinel value -- otherwise defining it later would not move the hash.
	//
	// Changing the composition invalidates every existing stamp, which costs one rebuild per asset and
	// is exactly the intended effect.
	//
	// The source text is hashed with its line endings made LF first. Git checks the same commit out
	// with CRLF on a Windows machine with core.autocrlf and LF everywhere else, and a key that read
	// the CR made each checkout call the other's assets stale: every editor start regenerated and
	// resaved them, back and forth, with nothing changed. A line ending carries no meaning in a
	// DreamShader source (the lexer takes CRLF, CR and LF alike), so folding them changes no build.
	// Only the source text is folded, not the defines: a define value is length-prefixed text, and
	// rewriting it under its old length would break the injectivity the fragment builder promises.
	// LF text hashes exactly as before, so no stamp written from an LF checkout moves; see
	// BuildLegacySourceHash for the stamps written from CRLF ones.
	static FString HashBuildKey(const FString& SourceText, const UE::DreamShader::FDreamShaderDefineValueMap& TouchedDefines);

	FString NormalizeSourceLineEndings(const FString& Text)
	{
		int32 CarriageReturnIndex = INDEX_NONE;
		if (!Text.FindChar(TEXT('\r'), CarriageReturnIndex))
		{
			return Text;
		}

		FString Normalized;
		Normalized.Reserve(Text.Len());
		Normalized.AppendChars(*Text, CarriageReturnIndex);
		const int32 Length = Text.Len();
		for (int32 Index = CarriageReturnIndex; Index < Length; ++Index)
		{
			const TCHAR Char = Text[Index];
			if (Char != TEXT('\r'))
			{
				Normalized.AppendChar(Char);
				continue;
			}
			// CRLF and a lone CR both end one line.
			Normalized.AppendChar(TEXT('\n'));
			if (Index + 1 < Length && Text[Index + 1] == TEXT('\n'))
			{
				++Index;
			}
		}
		return Normalized;
	}

	FString BuildSourceHash(const FString& SourceText, const UE::DreamShader::FDreamShaderDefineValueMap& TouchedDefines)
	{
		return HashBuildKey(NormalizeSourceLineEndings(SourceText), TouchedDefines);
	}

	// The key a DreamShader before the line-ending fold stamped for this text: the same composition
	// over the text as read, CRs included. Empty when the text has no CR, because the two keys are then
	// the same and there is nothing extra to accept.
	//
	// Accepted beside the current key by IsGeneratedAssetSourceCurrent, so a project checked out CRLF
	// -- which on Windows is most of them, and every asset in such a project was stamped from CRLF --
	// does not regenerate and resave everything once on upgrade only to write identical graphs under a
	// new stamp. An asset whose stamp matches the legacy key was built from this exact text in this
	// exact context, so taking it as current is as exact as taking the current key. The next real
	// rebuild of the asset writes the current key, and the legacy one stops mattering. Retire this with
	// the next BuildKeyVersion bump, which rebuilds every asset anyway.
	FString BuildLegacySourceHash(const FString& SourceText, const UE::DreamShader::FDreamShaderDefineValueMap& TouchedDefines)
	{
		int32 CarriageReturnIndex = INDEX_NONE;
		if (!SourceText.FindChar(TEXT('\r'), CarriageReturnIndex))
		{
			return FString();
		}
		return HashBuildKey(SourceText, TouchedDefines);
	}

	static FString HashBuildKey(const FString& SourceText, const UE::DreamShader::FDreamShaderDefineValueMap& TouchedDefines)
	{
		FString BuildKey = FString::Printf( // I18N-EXEMPT: build key material, never displayed
			TEXT("%s|Plugin=%s|Engine=%d.%d|"),
			BuildKeyVersion,
			*GetDreamShaderPluginVersion(),
			DREAMSHADER_UE_MAJOR,
			DREAMSHADER_UE_MINOR);
		AppendSettingsToBuildKey(BuildKey);
		// Sorted by the fragment builder, for the same reason AppendSettingsToBuildKey sorts: TMap
		// iteration order is not stable, and an unsorted fold would hash the same inputs differently
		// from one run to the next -- which reads as "every asset is stale, every time".
		BuildKey += FString::Printf( // I18N-EXEMPT: build key material, never displayed
			TEXT("Defines=%s|"),
			*UE::DreamShader::BuildDreamShaderDefineKeyFragment(TouchedDefines));
		// A separator the source text cannot supply on its own, so no source can spell a prefix that
		// collides with a different context's.
		BuildKey += TEXT("\n--\n");
		BuildKey += SourceText;

		return FString::Printf(TEXT("%08x"), FCrc::StrCrc32(*BuildKey)); /* I18N-EXEMPT: deferred codegen or compatibility path */
	}

	bool IsGeneratedAssetSourceCurrent(UObject* Asset, const FString& SourceFilePath, const FString& SourceHash, const FString& LegacySourceHash)
	{
		if (!Asset || SourceHash.IsEmpty())
		{
			return false;
		}

		const FString ExistingSourceFile = GetSourceMetadataValue(Asset, TEXT("DreamShader.SourceFile"));
		if (ExistingSourceFile.IsEmpty())
		{
			return false;
		}

		const FString ExistingSourceHash = GetSourceMetadataValue(Asset, TEXT("DreamShader.SourceHash"));

		// A ThinCustom instance written by an older DreamShader holds the building machine's absolute source path in
		// its own SourceFilePath. Not current, so the next build rewrites it once and the path leaves the asset.
		if (const UDreamShaderMaterialInstance* Instance = Cast<UDreamShaderMaterialInstance>(Asset))
		{
			if (!Instance->SourceFilePath.IsEmpty() && !IsPortableSourceStamp(Instance->SourceFilePath))
			{
				return false;
			}
		}

		// Compare the machine-independent source path (as stamped by ApplySourceMetadata): a different
		// machine or a moved project recognizes its own generated assets instead of regenerating them, and
		// an older stamp's absolute path never equals it, so that asset is rebuilt once and loses the path.
		// The content hash is the primary identity; the path disambiguates two sources that hash alike.
		// A stamp written before the line-ending fold from a CRLF checkout matches the legacy key (BuildLegacySourceHash).
		return ExistingSourceFile.Equals(MakeProjectRelativeSourcePath(SourceFilePath), ESearchCase::IgnoreCase)
			&& (ExistingSourceHash.Equals(SourceHash, ESearchCase::CaseSensitive)
				|| (!LegacySourceHash.IsEmpty() && ExistingSourceHash.Equals(LegacySourceHash, ESearchCase::CaseSensitive)));
	}

	bool HasDreamShaderSourceMetadata(UObject* Asset)
	{
		// DreamShader stamps DreamShader.SourceFile on every asset it generates; its presence is the
		// ownership marker used to decide whether an existing asset is safe to regenerate over.
		return !GetSourceMetadataValue(Asset, TEXT("DreamShader.SourceFile")).IsEmpty();
	}

	FString GetGeneratedAssetSourceFile(UObject* Asset)
	{
		return GetSourceMetadataValue(Asset, TEXT("DreamShader.SourceFile"));
	}

	FString GetOutputDigestMetadata(UObject* Asset)
	{
		return GetSourceMetadataValue(Asset, TEXT("DreamShader.OutputDigest"));
	}

	FString GetGeneratedAssetSourceHash(UObject* Asset)
	{
		return GetSourceMetadataValue(Asset, TEXT("DreamShader.SourceHash"));
	}

	void ApplyOutputDigestMetadata(UObject* Asset)
	{
		const TArray<FString> ClassPathNames = CollectDigestClassPathNames(Asset);
		const FString Digest = BuildOutputDigest(Asset, MakeDigestSchemaTagForClasses(ClassPathNames));
		if (Digest.IsEmpty())
		{
			// An asset class the digest does not cover. Leave any previous stamp alone rather than
			// writing an empty one: a stale stamp is still readable as "schema mismatch", whereas an
			// empty one is indistinguishable from never having been stamped.
			return;
		}

		SetSourceMetadataValue(Asset, TEXT("DreamShader.OutputDigest"), Digest);
		// The classes the tag was computed over, so ClassifyGeneratedAsset can recompute the SAME tag
		// later whatever the graph holds by then. Class path names never contain ';'.
		SetSourceMetadataValue(Asset, TEXT("DreamShader.OutputDigestClasses"), FString::Join(ClassPathNames, TEXT(";")));
	}

	EDreamShaderDigestState ClassifyGeneratedAsset(UObject* Asset)
	{
		if (!HasDreamShaderSourceMetadata(Asset))
		{
			return EDreamShaderDigestState::Foreign;
		}

		const FString StampedDigest = GetOutputDigestMetadata(Asset);
		if (StampedDigest.IsEmpty())
		{
			return EDreamShaderDigestState::Unstamped;
		}

		// Schema first: a stamp written by a different digest format or a different engine cannot be
		// compared against one written now, and reporting the difference as divergence would flag
		// every generated asset in the project the moment either moves.
		//
		// The tag is recomputed over the classes recorded WITH the stamp, not over the asset as it
		// stands: the whole point of this check is to notice a graph that changed, and a hand-added
		// node is usually a class the generated graph never had. A stamp without the class list (one
		// written before the list existed) falls back to the asset's current classes, which reads a
		// class-adding hand edit as Unstamped once -- the first rebuild restamps it with the list.
		const FString StampedClasses = GetSourceMetadataValue(Asset, TEXT("DreamShader.OutputDigestClasses"));
		TArray<FString> ClassPathNames;
		if (!StampedClasses.IsEmpty())
		{
			StampedClasses.ParseIntoArray(ClassPathNames, TEXT(";"), /*InCullEmpty*/ true);
		}
		else
		{
			ClassPathNames = CollectDigestClassPathNames(Asset);
		}
		const FString SchemaTag = MakeDigestSchemaTagForClasses(ClassPathNames);
		if (!StampedDigest.StartsWith(SchemaTag + TEXT(":"), ESearchCase::CaseSensitive))
		{
			return EDreamShaderDigestState::Unstamped;
		}

		const FString CurrentDigest = BuildOutputDigest(Asset, SchemaTag);
		if (CurrentDigest.IsEmpty())
		{
			return EDreamShaderDigestState::Unstamped;
		}

		if (!CurrentDigest.Equals(StampedDigest, ESearchCase::CaseSensitive))
		{
			return EDreamShaderDigestState::Diverged;
		}

		// The generated content matches. A ThinCustom instance carrying parameter overrides on top of
		// it is Tweaked rather than plain Generated: the same asset, plus tuning the rebuild will carry
		// across. Reported so the browser can say so; deliberately NOT a refusal -- every caller that
		// gates on divergence compares against Diverged.
		return GeneratedInstanceHasParameterOverrides(Asset)
			? EDreamShaderDigestState::Tweaked
			: EDreamShaderDigestState::Generated;
	}

	void ClearDreamShaderMetadata(UObject* Asset)
	{
		RemoveSourceMetadataValue(Asset, TEXT("DreamShader.SourceFile"));
		RemoveSourceMetadataValue(Asset, TEXT("DreamShader.SourceHash"));
		RemoveSourceMetadataValue(Asset, TEXT("DreamShader.OutputDigest"));
		RemoveSourceMetadataValue(Asset, TEXT("DreamShader.OutputDigestClasses"));
	}

	namespace
	{
		// Deliberately not a bForce parameter. bForce means "ignore the source hash", and the editor's
		// own startup sweep passes it on every file -- so honouring it here would leave the gate dead
		// in the one mode that matters most. Overwriting a hand edit is a decision only a person can
		// make, and this is how that decision reaches the generator without threading a second flag
		// through every compile entry point.
		int32 GRevertDivergedAssetsDepth = 0;
	}

	FScopedDreamShaderRevertDiverged::FScopedDreamShaderRevertDiverged()
	{
		++GRevertDivergedAssetsDepth;
	}

	FScopedDreamShaderRevertDiverged::~FScopedDreamShaderRevertDiverged()
	{
		--GRevertDivergedAssetsDepth;
	}

	bool IsRevertingDivergedAssets()
	{
		return GRevertDivergedAssetsDepth > 0;
	}

	bool CheckGeneratedAssetNotDiverged(UObject* Asset, FDreamShaderError& OutError)
	{
		if (IsRevertingDivergedAssets() || ClassifyGeneratedAsset(Asset) != EDreamShaderDigestState::Diverged)
		{
			return true;
		}

		const FString SourceFile = GetGeneratedAssetSourceFile(Asset);
		// Two sentences, because the previous four were long enough that nobody read to the part that
		// said what to do. The rest of the explanation lives in Docs/generation/divergence.md, and the
		// three answers are now one click away in the notification the bridge raises from this.
		//
		// "Asset '<path>' was edited by hand since DreamShader generated it from '<source>'" is a
		// parsing anchor as well as a sentence: Bridge/DreamShaderDivergenceNotice.h reads the asset
		// and the source back out of this message to build that notification, because nothing else
		// survives the trip (the compile result carries no code, and the generator's wrappers replace
		// DSH8115 with a per-asset-type code). Reword it there too, or the notification stops firing.
		//
		// A Custom Pass pipeline has no DreamShader entry in its Content Browser menu: its Revert and Adopt are buttons of its
		// details panel (DreamShaderEditor, Pass/DreamPassPipelineCustomization.cpp), and all three answers are on its row of
		// the Material Content Browser. Only the second sentence differs, so the anchor above stays one string.
		const TCHAR* const WhereTheAnswersAre = Asset->IsA<UDreamPassPipeline>()
			? TEXT("Use the notification, the Revert to Source and Adopt Into Source buttons of the pipeline's details panel, or its row in the Material Content Browser, and choose one: Revert to Source, Adopt Into Source, or Detach From DreamShader.") /* I18N-EXEMPT: deferred codegen or compatibility path */
			: TEXT("Use the notification, or right-click the asset > DreamShader, and choose one: Revert to Source, Adopt Into Source, or Detach From DreamShader."); /* I18N-EXEMPT: deferred codegen or compatibility path */
		return FailWith(OutError, TEXT("DSH8115"), FString::Printf( /* I18N-EXEMPT: deferred codegen or compatibility path */ TEXT("Asset '%s' was edited by hand since DreamShader generated it from '%s', so it was NOT rebuilt (rebuilding would destroy those edits). %s"), *Asset->GetPathName(), *SourceFile, WhereTheAnswersAre));
	}

	void ApplySourceMetadata(UObject* Asset, const FString& SourceFilePath)
	{
		ApplySourceMetadata(Asset, SourceFilePath, FString());
	}

	void ApplySourceMetadata(UObject* Asset, const FString& SourceFilePath, const FString& SourceHash)
	{
		if (!Asset)
		{
			return;
		}

		UPackage* Package = Asset->GetOutermost();
		if (!Package)
		{
			return;
		}

#if DREAMSHADER_UE_VERSION_AT_LEAST(5, 6)
		FMetaData& MetaData = Package->GetMetaData();
		MetaData.SetValue(Asset, TEXT("DreamShader.SourceFile"), *MakeProjectRelativeSourcePath(SourceFilePath));
		if (!SourceHash.IsEmpty())
		{
			MetaData.SetValue(Asset, TEXT("DreamShader.SourceHash"), *SourceHash);
		}
#else
		UMetaData* MetaData = Package->GetMetaData();
		if (!MetaData)
		{
			return;
		}
		MetaData->SetValue(Asset, TEXT("DreamShader.SourceFile"), *MakeProjectRelativeSourcePath(SourceFilePath));
		if (!SourceHash.IsEmpty())
		{
			MetaData->SetValue(Asset, TEXT("DreamShader.SourceHash"), *SourceHash);
		}
#endif
	}

#if WITH_DEV_AUTOMATION_TESTS
	FDreamShaderAssetSaveFailurePredicate& GetDreamShaderAssetSaveFailureOverride()
	{
		static FDreamShaderAssetSaveFailurePredicate Predicate;
		return Predicate;
	}
#endif

	namespace
	{
		bool SaveGeneratedPackages(const TArray<UPackage*>& Packages)
		{
#if WITH_DEV_AUTOMATION_TESTS
			const FDreamShaderAssetSaveFailurePredicate& FailureOverride = GetDreamShaderAssetSaveFailureOverride();
			if (FailureOverride && FailureOverride(Packages))
			{
				return false;
			}
#endif
			return UEditorLoadingAndSavingUtils::SavePackages(Packages, true);
		}

		void InvalidateFailedSave(UObject* Asset)
		{
			// The graph was built successfully, but its new source hash must not hide an unsaved package on retry.
			// Keep ownership and the digest of that graph: a hand edit made after this failure must still be refused.
			RemoveSourceMetadataValue(Asset, TEXT("DreamShader.SourceHash"));
			Asset->MarkPackageDirty();
		}
	}

	bool SaveAssetPackage(UObject* Asset, FDreamShaderError& OutError)
	{
		check(Asset);

		TArray<UPackage*> PackagesToSave;
		PackagesToSave.Add(Asset->GetOutermost());
		if (!SaveGeneratedPackages(PackagesToSave))
		{
			InvalidateFailedSave(Asset);
			return FailWith(OutError, TEXT("DSH8116"), FString::Printf(TEXT("Generated DreamShader asset '%s' could not be saved."), *Asset->GetPathName())); /* I18N-EXEMPT: deferred codegen or compatibility path */
		}

		// The package has a file now, so it is not "newly created" whoever marked it so in the meantime (the engine's
		// save clears the flag itself; FAssetRegistryModule::AssetCreated sets it again when called on a saved package).
		Asset->GetOutermost()->ClearPackageFlags(PKG_NewlyCreated);
		return true;
	}

	bool SaveAssetPackages(const TArray<UObject*>& Assets, FDreamShaderError& OutError)
	{
		// One SavePackages call for a dependent asset PAIR (e.g. a ThinCustom base material and the
		// instance parented to it): SavePackages saves exactly the packages passed in -- it does NOT
		// gather referenced (parent) packages -- so both must be listed explicitly, and both must be
		// dirty (bOnlyDirty=true).
		TArray<UPackage*> PackagesToSave;
		PackagesToSave.Reserve(Assets.Num());
		for (UObject* Asset : Assets)
		{
			check(Asset);
			PackagesToSave.AddUnique(Asset->GetOutermost());
		}

		if (!SaveGeneratedPackages(PackagesToSave))
		{
			FString FailedAssetList;
			for (UObject* Asset : Assets)
			{
				// A batch can save some packages before another fails. Retry the whole generated set, including
				// dependent exports whose in-memory configuration already matches the source now.
				InvalidateFailedSave(Asset);
				FailedAssetList += FString::Printf(TEXT(" '%s'"), *Asset->GetPathName()); /* I18N-EXEMPT: deferred codegen or compatibility path */
			}
			return FailWith(OutError, TEXT("DSH8117"), FString::Printf(TEXT("Generated DreamShader asset packages could not be saved.%s"), *FailedAssetList)); /* I18N-EXEMPT: deferred codegen or compatibility path */
		}

		for (UPackage* Package : PackagesToSave)
		{
			Package->ClearPackageFlags(PKG_NewlyCreated);
		}
		return true;
	}
}
