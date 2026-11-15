#ifndef FUSION_UI_DETAIL_FONT_REGISTRY_HPP
#define FUSION_UI_DETAIL_FONT_REGISTRY_HPP

// R16：字体注册表。App 拥有唯一实例；控件/facade 只拿 FontSpec 来 Resolve。
//
// 关键约束（AGENTS.md R16 / docs/FONTS.md）：
//   · 缓存 key = 完整 FontSpec（families 顺序 + weight/style/stretch/size/features）
//     + 排版属性（对齐/换行/行距）。命中只做一次哈希查找，不创建 format；
//   · 只有本文件允许调用 IDWriteFactory::CreateTextFormat；
//   · families 按顺序回退：首选 family 不存在时自动落到下一个并计入 fallbackHits；
//   · LoadFontFile / LoadFontCollection 只允许初始化期（首次 Resolve 之前）。
//
// 线程（docs/THREADING.md）：Resolve 任意线程可调用，使用每线程 TextFormat 缓存；
// Initialize 递增代际使旧缓存失效。没有共享 map 锁，最坏阻塞 = 一次 CreateTextFormat。

#include "fusion/ui/gfx/font.hpp"
#include "fusion/ui/core/ui_component.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <semaphore>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <dwrite_2.h>
#include <dwrite_3.h>
#include <wrl.h>

namespace fusion::ui {

	using Microsoft::WRL::ComPtr;

	// format 的排版属性也进缓存 key：format 一旦进缓存就**不可再改**
	// （否则两个控件共用同一 format 时互相污染）。
	struct FontFormatOptions {
		DWRITE_TEXT_ALIGNMENT textAlignment = DWRITE_TEXT_ALIGNMENT_LEADING;
		DWRITE_PARAGRAPH_ALIGNMENT paragraphAlignment = DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
		DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP;
		float lineSpacing = 0.0f;
	};

	namespace detail {
		// 字重/字宽/字号/feature 的稳定字节序列（FNV-1a 64）。
		struct FontKeyHasher {
			std::uint64_t hash = 1469598103934665603ull;
			void Bytes(const void* data, std::size_t size) {
				const auto* bytes = static_cast<const unsigned char*>(data);
				for (std::size_t index = 0; index < size; ++index) {
					hash ^= bytes[index];
					hash *= 1099511628211ull;
				}
			}
			template <typename T>
			void Value(const T& value) {
				Bytes(&value, sizeof(T));
			}
		};
	} // namespace detail

	class FontRegistry {
	public:
		// 默认回退链：拉丁 → 中文 → emoji。用户可整体替换 DefaultFont。
		static FontSpec BuiltinDefault() {
			FontSpec spec;
			spec.families = { L"Segoe UI", L"Microsoft YaHei", L"Segoe UI Emoji" };
			spec.size = 13.0f;
			return spec;
		}

		FontRegistry() = default;
		explicit FontRegistry(ComPtr<IDWriteFactory> factory, FontSpec defaultFont = BuiltinDefault()) {
			Initialize(std::move(factory), std::move(defaultFont));
		}

		// 只允许在创建控件之前调用一次；重复调用只更新 factory / 默认 spec。
		void Initialize(ComPtr<IDWriteFactory> factory, FontSpec defaultFont = BuiltinDefault()) {
			factory_ = std::move(factory);
			factory5_.Reset();
			factory2_.Reset();
			systemCollection_.Reset();
			if (factory_) {
				factory_.As(&factory2_);
				factory_.As(&factory5_);
				factory_->GetSystemFontCollection(&systemCollection_, FALSE);
			}
			DefaultFont = std::move(defaultFont);
			sealed_ = false;
			cache_.clear();
			fontCacheGeneration_.fetch_add(1, std::memory_order_acq_rel);
			hits_.store(0, std::memory_order_relaxed);
			misses_.store(0, std::memory_order_relaxed);
			fallbackHits_.store(0, std::memory_order_relaxed);
			missingGlyphs_.store(0, std::memory_order_relaxed);
		}

		[[nodiscard]] bool Ready() const {
			return factory_ != nullptr;
		}

		[[nodiscard]] IDWriteFactory* Factory() const {
			return factory_.Get();
		}

		// ---- 自定义字体（初始化期）----
		// 返回 false：路径不存在 / 工厂不支持 IDWriteFactory5 / 已经进入运行期。
		bool LoadFontFile(std::wstring_view path) {
			std::vector<std::wstring> paths{ std::wstring(path) };
			return LoadFontCollection(paths);
		}

		bool LoadFontCollection(std::span<const std::wstring> paths) {
			std::vector<std::wstring> files(paths.begin(), paths.end());
			return LoadFontCollection(files);
		}

		bool LoadFontCollection(const std::vector<std::wstring>& paths) {
			if (!factory5_ || sealed_) {
				return false;
			}
			ComPtr<IDWriteFontSetBuilder1> builder;
			if (FAILED(factory5_->CreateFontSetBuilder(&builder)) || !builder) {
				return false;
			}
			bool any = false;
			for (const auto& path : paths) {
				if (path.empty()) {
					continue;
				}
				ComPtr<IDWriteFontFile> file;
				if (FAILED(factory5_->CreateFontFileReference(path.c_str(), nullptr, &file)) || !file) {
					continue;
				}
				if (SUCCEEDED(builder->AddFontFile(file.Get()))) {
					any = true;
				}
			}
			if (!any) {
				return false;
			}
			ComPtr<IDWriteFontSet> fontSet;
			if (FAILED(builder->CreateFontSet(&fontSet)) || !fontSet) {
				return false;
			}
			ComPtr<IDWriteFontCollection1> collection1;
			if (FAILED(factory5_->CreateFontCollectionFromFontSet(fontSet.Get(), &collection1)) || !collection1) {
				return false;
			}
			ComPtr<IDWriteFontCollection> collection;
			if (FAILED(collection1.As(&collection)) || !collection) {
				return false;
			}
			customCollection_ = std::move(collection);
			return true;
		}

		// 自定义字体集合里可用的 family 名（验收/诊断用）。
		[[nodiscard]] std::vector<std::wstring> LoadedFamilies() const {
			std::vector<std::wstring> result;
			if (!customCollection_) {
				return result;
			}
			const UINT32 count = customCollection_->GetFontFamilyCount();
			for (UINT32 index = 0; index < count; ++index) {
				ComPtr<IDWriteFontFamily> family;
				if (FAILED(customCollection_->GetFontFamily(index, &family)) || !family) {
					continue;
				}
				ComPtr<IDWriteLocalizedStrings> names;
				if (FAILED(family->GetFamilyNames(&names)) || !names) {
					continue;
				}
				UINT32 nameIndex = 0;
				BOOL exists = FALSE;
				if (FAILED(names->FindLocaleName(L"en-us", &nameIndex, &exists)) || !exists) {
					nameIndex = 0;
				}
				UINT32 length = 0;
				if (FAILED(names->GetStringLength(nameIndex, &length))) {
					continue;
				}
				std::wstring name(length + 1, L'\0');
				if (SUCCEEDED(names->GetString(nameIndex, name.data(), length + 1))) {
					name.resize(length);
					result.push_back(std::move(name));
				}
			}
			return result;
		}

		// ---- 解析 ----
		FontHandle Resolve(const FontSpec& spec) {
			return ResolveFormat(spec, FontFormatOptions{});
		}

		struct CacheEntry {
			FontSpec spec{};
			FontFormatOptions options{};
			std::shared_ptr<IDWriteTextFormat> format{};
		};

		FontHandle ResolveFormat(const FontSpec& spec, const FontFormatOptions& options) {
			const FontSpec effective = EffectiveSpec(spec);
			const std::uint64_t key = KeyOf(effective, options);
			// R4：每线程独立缓存，读端无锁；Initialize 递增代际使旧线程缓存自然失效。
			struct ThreadLocalCache {
				std::uint64_t generation = 0;
				std::unordered_map<std::uint64_t, std::vector<CacheEntry>> buckets;
			};
			thread_local ThreadLocalCache tls;
			const std::uint64_t generation = fontCacheGeneration_.load(std::memory_order_acquire);
			if (tls.generation != generation) {
				tls.buckets.clear();
				tls.generation = generation;
			}
			auto& bucket = tls.buckets[key];
			for (auto& entry : bucket) {
				if (FontSpecEqual(entry.spec, effective)
					&& entry.options.textAlignment == options.textAlignment
					&& entry.options.paragraphAlignment == options.paragraphAlignment
					&& entry.options.wrapping == options.wrapping
					&& std::abs(entry.options.lineSpacing - options.lineSpacing) <= 0.001f) {
					hits_.fetch_add(1, std::memory_order_relaxed);
					return FontHandle(entry.format);
				}
			}
			sealed_ = true;
			auto format = CreateFormatLocked(effective, options);
			if (!format) {
				return {};
			}
			misses_.fetch_add(1, std::memory_order_relaxed);
			CacheEntry entry;
			entry.spec = effective;
			entry.options = options;
			entry.format = format;
			bucket.push_back(std::move(entry));
			return FontHandle(std::move(format));
		}

		// ---- 统计 ----
		[[nodiscard]] FontStats Stats() const {
			FontStats stats;
			stats.cacheHits = hits_.load(std::memory_order_relaxed);
			stats.cacheMisses = misses_.load(std::memory_order_relaxed);
			stats.fallbackHits = fallbackHits_.load(std::memory_order_relaxed);
			stats.missingGlyphs = missingGlyphs_.load(std::memory_order_relaxed);
			return stats;
		}

		void ResetStats() {
			hits_.store(0, std::memory_order_relaxed);
			misses_.store(0, std::memory_order_relaxed);
			fallbackHits_.store(0, std::memory_order_relaxed);
			missingGlyphs_.store(0, std::memory_order_relaxed);
		}

		// 缺字形计数：让 DWrite 真正排版并遍历所有 glyph run，统计 .notdef(glyph 0)。
		// 这是验收口径（mixed line missingGlyphs=0）；不在渲染热路径调用。
		std::size_t CountMissingGlyphs(const FontSpec& spec, std::wstring_view text) {
			return CountMissingGlyphs(Resolve(spec), text);
		}

		std::size_t CountMissingGlyphs(const FontHandle& handle, std::wstring_view text) {
			if (!handle || !factory_ || text.empty()) {
				return 0;
			}
			ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
				handle.Get(), 4096.0f, 4096.0f, &layout)) || !layout) {
				return 0;
			}
			MissingGlyphSink sink;
			layout->Draw(nullptr, &sink, 0.0f, 0.0f);
			missingGlyphs_.fetch_add(sink.count, std::memory_order_relaxed);
			return sink.count;
		}

		// 用真实排版量一个 FontSpec 的宽高（验收：run 级 size 是否真的落到 layout 上）。
		D2D1_SIZE_F MeasureText(const FontSpec& spec, std::wstring_view text, float maxWidth = 4096.0f) {
			FontHandle handle = Resolve(spec);
			if (!handle || !factory_ || text.empty()) {
				return D2D1::SizeF();
			}
			ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
				handle.Get(), maxWidth, 4096.0f, &layout)) || !layout) {
				return D2D1::SizeF();
			}
			DWRITE_TEXT_METRICS metrics{};
			layout->GetMetrics(&metrics);
			return D2D1::SizeF(metrics.width, metrics.height);
		}

		// 用 IDWriteFontFallback::MapCharacters 探测"基字体缺字、系统回退接手"的次数。
		// 每发现一段被回退到**不同 family** 的字符就 fallbackHits++ 并返回段数。
		std::size_t ProbeFallback(const FontSpec& spec, std::wstring_view text) {
			const FontSpec effective = EffectiveSpec(spec);
			std::wstring baseFamily;
			ComPtr<IDWriteFontCollection> collection;
			{
					baseFamily = SelectBaseFamilyLocked(effective, &collection);
			}
			if (baseFamily.empty() || text.empty() || !factory2_) {
				return 0;
			}
			ComPtr<IDWriteFontFallback> fallback;
			if (FAILED(factory2_->GetSystemFontFallback(&fallback)) || !fallback) {
				return 0;
			}
			AnalysisSource source(text);
			std::size_t segments = 0;
			UINT32 position = 0;
			while (position < text.size()) {
				UINT32 mappedLength = 0;
				ComPtr<IDWriteFont> mappedFont;
				FLOAT scale = 1.0f;
				const HRESULT hr = fallback->MapCharacters(&source, position,
					static_cast<UINT32>(text.size()) - position,
					collection.Get(), baseFamily.c_str(),
					effective.weight, effective.style, effective.stretch,
					&mappedLength, &mappedFont, &scale);
				if (FAILED(hr) || mappedLength == 0) {
					break;
				}
				if (mappedFont && !SameFamily(mappedFont.Get(), baseFamily)) {
					++segments;
				}
				position += mappedLength;
			}
			if (segments > 0) {
				fallbackHits_.fetch_add(segments, std::memory_order_relaxed);
			}
			return segments;
		}

		// DefaultFont：全局默认。改它只影响之后新建的控件（R16.5）。
		Property<FontSpec, FontSpecEqualComparator> DefaultFont{ BuiltinDefault() };

	private:


		// 缺字形渲染器：只统计 glyph 0，不真正绘制。
		struct MissingGlyphSink final : IDWriteTextRenderer {
			std::size_t count = 0;

			HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
				if (!object) {
					return E_POINTER;
				}
				if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextRenderer) || riid == __uuidof(IDWritePixelSnapping)) {
					*object = static_cast<IDWriteTextRenderer*>(this);
					AddRef();
					return S_OK;
				}
				*object = nullptr;
				return E_NOINTERFACE;
			}
			ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
			ULONG STDMETHODCALLTYPE Release() override { return 1; }

			HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override {
				*disabled = TRUE;
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
				*transform = DWRITE_MATRIX{ 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixelsPerDip) override {
				*pixelsPerDip = 1.0f;
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT, FLOAT, DWRITE_MEASURING_MODE,
				const DWRITE_GLYPH_RUN* glyphRun, const DWRITE_GLYPH_RUN_DESCRIPTION*, IUnknown*) override {
				if (glyphRun && glyphRun->glyphIndices) {
					for (UINT32 index = 0; index < glyphRun->glyphCount; ++index) {
						if (glyphRun->glyphIndices[index] == 0) {
							++count;
						}
					}
				}
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override {
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override {
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override {
				return S_OK;
			}
		};

		// MapCharacters 的文本源：只覆盖 [0, text.size())。
		struct AnalysisSource final : IDWriteTextAnalysisSource {
			std::wstring_view text;

			explicit AnalysisSource(std::wstring_view value) : text(value) {}

			HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
				if (!object) {
					return E_POINTER;
				}
				if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextAnalysisSource)) {
					*object = static_cast<IDWriteTextAnalysisSource*>(this);
					AddRef();
					return S_OK;
				}
				*object = nullptr;
				return E_NOINTERFACE;
			}
			ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
			ULONG STDMETHODCALLTYPE Release() override { return 1; }

			HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 position, const WCHAR** string, UINT32* length) override {
				if (position >= text.size()) {
					*string = nullptr;
					*length = 0;
					return S_OK;
				}
				*string = text.data() + position;
				*length = static_cast<UINT32>(text.size() - position);
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 position, const WCHAR** string, UINT32* length) override {
				if (position == 0 || position > text.size()) {
					*string = nullptr;
					*length = 0;
					return S_OK;
				}
				*string = text.data();
				*length = position;
				return S_OK;
			}
			DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
				return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
			}
			HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32, UINT32* length, const WCHAR** localeName) override {
				if (length) {
					*length = 0;
				}
				*localeName = L"en-us";
				return S_OK;
			}
			HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32, UINT32* length, IDWriteNumberSubstitution** substitution) override {
				*length = static_cast<UINT32>(text.size());
				*substitution = nullptr;
				return S_OK;
			}
		};

		FontSpec EffectiveSpec(const FontSpec& spec) const {
			FontSpec effective = spec;
			if (effective.families.empty()) {
				effective.families = DefaultFont.Get().families;
			}
			if (effective.families.empty()) {
				effective.families = BuiltinDefault().families;
			}
			if (!(effective.size > 0.0f)) {
				effective.size = 14.0f;
			}
			return effective;
		}

		static std::uint64_t KeyOf(const FontSpec& spec, const FontFormatOptions& options) {
			detail::FontKeyHasher hasher;
			hasher.Value(spec.weight);
			hasher.Value(spec.style);
			hasher.Value(spec.stretch);
			hasher.Value(spec.size);
			for (const auto& family : spec.families) {
				const std::uint64_t length = family.size();
				hasher.Value(length);
				hasher.Bytes(family.data(), family.size() * sizeof(wchar_t));
			}
			const std::uint64_t familyCount = spec.families.size();
			hasher.Value(familyCount);
			for (const auto& feature : spec.features) {
				hasher.Value(feature.nameTag);
				hasher.Value(feature.parameter);
			}
			hasher.Value(options.textAlignment);
			hasher.Value(options.paragraphAlignment);
			hasher.Value(options.wrapping);
			hasher.Value(options.lineSpacing);
			return hasher.hash;
		}

		CacheEntry* FindLocked(std::uint64_t key, const FontSpec& spec, const FontFormatOptions& options) {
			const auto found = cache_.find(key);
			if (found == cache_.end()) {
				return nullptr;
			}
			for (auto& entry : found->second) {
				if (FontSpecEqual(entry.spec, spec)
					&& entry.options.textAlignment == options.textAlignment
					&& entry.options.paragraphAlignment == options.paragraphAlignment
					&& entry.options.wrapping == options.wrapping
					&& std::abs(entry.options.lineSpacing - options.lineSpacing) <= 0.001f) {
					return &entry;
				}
			}
			return nullptr;
		}

		bool FamilyInCollection(IDWriteFontCollection* collection, const std::wstring& family) const {
			if (!collection || family.empty()) {
				return false;
			}
			UINT32 index = 0;
			BOOL exists = FALSE;
			return SUCCEEDED(collection->FindFamilyName(family.c_str(), &index, &exists)) && exists;
		}

		// 按 families 顺序选第一个真实存在的 family；第 2 个及以后命中计 fallbackHits。
		std::wstring SelectBaseFamilyLocked(const FontSpec& spec, ComPtr<IDWriteFontCollection>* outCollection) {
			for (std::size_t index = 0; index < spec.families.size(); ++index) {
				const std::wstring& family = spec.families[index];
				ComPtr<IDWriteFontCollection> collection;
				if (customCollection_ && FamilyInCollection(customCollection_.Get(), family)) {
					collection = customCollection_;
				}
				else if (FamilyInCollection(systemCollection_.Get(), family)) {
					collection = systemCollection_;
				}
				if (!collection) {
					continue;
				}
				if (index > 0) {
					fallbackHits_.fetch_add(1, std::memory_order_relaxed);
				}
				if (outCollection) {
					*outCollection = collection;
				}
				return family;
			}
			// 一个都找不到：仍用首选名 + 系统回退（MapCharacters 会接手）。
			if (spec.families.size() > 1) {
				fallbackHits_.fetch_add(1, std::memory_order_relaxed);
			}
			if (outCollection) {
				*outCollection = customCollection_ ? customCollection_ : nullptr;
			}
			return spec.families.empty() ? BuiltinDefault().families.front() : spec.families.front();
		}

		std::shared_ptr<IDWriteTextFormat> CreateFormatLocked(const FontSpec& spec, const FontFormatOptions& options) {
			if (!factory_) {
				return {};
			}
			ComPtr<IDWriteFontCollection> collection;
			const std::wstring baseFamily = SelectBaseFamilyLocked(spec, &collection);
			ComPtr<IDWriteTextFormat> format;
			HRESULT hr = factory_->CreateTextFormat(baseFamily.c_str(), collection.Get(),
				spec.weight, spec.style, spec.stretch, spec.size, L"en-us", &format);
			if (FAILED(hr) || !format) {
				// 自定义集合/字体异常时退回系统集合，保证"回退链拿掉首选 family 仍渲染"。
				format.Reset();
				hr = factory_->CreateTextFormat(baseFamily.c_str(), nullptr,
					spec.weight, spec.style, spec.stretch, spec.size, L"en-us", &format);
			}
			if (FAILED(hr) || !format) {
				return {};
			}
			format->SetTextAlignment(options.textAlignment);
			format->SetParagraphAlignment(options.paragraphAlignment);
			format->SetWordWrapping(options.wrapping);
			if (options.lineSpacing > 0.0f) {
				format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
					options.lineSpacing, options.lineSpacing * 0.8f);
			}
			AttachFallbackLocked(format.Get(), spec, collection.Get(), baseFamily);
			return std::shared_ptr<IDWriteTextFormat>(format.Detach(),
				[](IDWriteTextFormat* pointer) { if (pointer) { pointer->Release(); } });
		}

		// families 顺序落成 IDWriteFontFallback 映射：基字体缺字时按顺序尝试。
		// 追加系统 CJK/emoji 家族兜底；构建失败就保持 DWrite 默认回退（仍能出字）。
		void AttachFallbackLocked(IDWriteTextFormat* format, const FontSpec& spec, IDWriteFontCollection* baseCollection, const std::wstring& baseFamily) {
			if (!format || spec.families.size() <= 1 || !factory2_) {
				return;
			}
			ComPtr<IDWriteTextFormat1> format1;
			if (FAILED(format->QueryInterface(IID_PPV_ARGS(&format1))) || !format1) {
				return;
			}
			ComPtr<IDWriteFontFallbackBuilder> builder;
			if (FAILED(factory2_->CreateFontFallbackBuilder(&builder)) || !builder) {
				return;
			}
			std::vector<std::wstring> chain = spec.families;
			const wchar_t* extra[] = { L"Microsoft YaHei UI", L"Microsoft YaHei", L"Segoe UI Emoji", L"Segoe UI Symbol" };
			for (const wchar_t* family : extra) {
				if (std::ranges::find(chain, family) == chain.end()) {
					chain.emplace_back(family);
				}
			}
			std::vector<const WCHAR*> names;
			names.reserve(chain.size());
			for (const auto& family : chain) {
				names.push_back(family.c_str());
			}
			const DWRITE_UNICODE_RANGE fullRange{ 0, 0x10FFFF };
			if (FAILED(builder->AddMapping(&fullRange, 1, names.data(), static_cast<UINT32>(names.size()),
				baseCollection, L"en-us", baseFamily.c_str(), 1.0f))) {
				return;
			}
			ComPtr<IDWriteFontFallback> fallback;
			if (FAILED(builder->CreateFontFallback(&fallback)) || !fallback) {
				return;
			}
			format1->SetFontFallback(fallback.Get());
		}

		static bool SameFamily(IDWriteFont* font, const std::wstring& family) {
			if (!font) {
				return false;
			}
			ComPtr<IDWriteFontFamily> fontFamily;
			if (FAILED(font->GetFontFamily(&fontFamily)) || !fontFamily) {
				return false;
			}
			ComPtr<IDWriteLocalizedStrings> names;
			if (FAILED(fontFamily->GetFamilyNames(&names)) || !names || names->GetCount() == 0) {
				return false;
			}
			UINT32 length = 0;
			if (FAILED(names->GetStringLength(0, &length))) {
				return false;
			}
			std::wstring name(length + 1, L'\0');
			if (FAILED(names->GetString(0, name.data(), length + 1))) {
				return false;
			}
			name.resize(length);
			return name == family;
		}

		// 缓存 map 与自定义集合的锁（R4 例外：不是属性路径）。

		ComPtr<IDWriteFactory> factory_;
		ComPtr<IDWriteFactory2> factory2_;
		ComPtr<IDWriteFactory5> factory5_;
		ComPtr<IDWriteFontCollection> systemCollection_;
		ComPtr<IDWriteFontCollection> customCollection_;
		std::unordered_map<std::uint64_t, std::vector<CacheEntry>> cache_;
		std::atomic<std::uint64_t> fontCacheGeneration_{ 0 };
		std::atomic<bool> sealed_{ false };
		std::atomic<std::uint64_t> hits_{ 0 };
		std::atomic<std::uint64_t> misses_{ 0 };
		std::atomic<std::uint64_t> fallbackHits_{ 0 };
		std::atomic<std::uint64_t> missingGlyphs_{ 0 };
	};

} // namespace fusion::ui

#endif  // FUSION_UI_DETAIL_FONT_REGISTRY_HPP
