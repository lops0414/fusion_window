import sys

path = r'D:\contribute\fusion_window\include\gallery\gallery_scene.hpp'
raw = open(path, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
txt = txt.replace('\r\n', '\n')


def sub(old, new, name):
    global txt
    n = txt.count(old)
    if n != 1:
        print('MISS', name, n)
        sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)


def cut(start, end, replacement, name):
    global txt
    s = txt.find(start)
    if s < 0:
        print('MISS start', name)
        sys.exit(1)
    e = txt.find(end, s)
    if e < 0:
        print('MISS end', name)
        sys.exit(1)
    txt = txt[:s] + replacement + txt[e:]
    print('ok', name)


sub('''#include "ui/native_ui.hpp"''',
    '''#include "gallery/catalog.hpp"
#include "ui/native_ui.hpp"
#include "utils/aver.hpp"''', 'includes')

sub('''		int PageCount() const {
			return static_cast<int>(std::size(kPageNames));
		}''',
    '''		int PageCount() const {
			return static_cast<int>(catalog::PageCount());
		}''', 'page count')

sub('''		const wchar_t* CurrentPageName() const {
			return PageName(currentPage_);
		}''',
    '''		const wchar_t* CurrentPageName() const {
			if (currentPage_ < 0 || currentPage_ >= PageCount()) {
				return L"";
			}
			return catalog::Pages()[static_cast<size_t>(currentPage_)].label;
		}''', 'current page name')

cut('''		// 一个页面的控件：标题 / 摘要 / 分类内容 / 代码提示。''',
    '''		void BuildGallery() {''',
    '''		// 页面构建需要的外部依赖：catalog 只拿引用 / 回调，不持有宿主。
		catalog::CatalogDeps MakeCatalogDeps() {
			return catalog::CatalogDeps{
				dwriteFactory_, d2dFactory_, titleFormat_, bodyFormat_, captionFormat_, fieldFormat_,
				surfaceColor_, surfaceAltColor_, outlineColor_, accentColor_, accentSoftColor_, textColor_, mutedTextColor_,
				[this](std::wstring_view text) { Note(text); },
				ProgressAnimation(),
				[this](int index) {
					if (pageRequest_) {
						pageRequest_(index);
					}
					else {
						ShowPage(index);
					}
				},
			};
		}

		// 一个页面的控件：标题 / 摘要 / 分类内容 / 代码提示。
		// 页面数据与控件工厂都在 gallery/catalog.hpp；这里只按序落场景，几何假设不变。
		void BuildPageContents(int index) {
			buildingPage_ = index;
			pageIds_.clear();
			const catalog::PageSpec& spec = catalog::Pages()[static_cast<size_t>(index)];
			AddPage(L"title", std::make_unique<gd::TextBlock>(spec.label, dwriteFactory_, titleFormat_, textColor_), 40.0f, false);
			AddPage(L"summary", std::make_unique<gd::TextBlock>(spec.description, dwriteFactory_, captionFormat_, mutedTextColor_), 30.0f, false);
			catalog::CatalogDeps deps = MakeCatalogDeps();
			auto first = spec.make(deps);
			aver::verify(first && deps.firstRowId, "catalog: 页面工厂必须建出首行并登记首行 id");
			AddPage(deps.firstRowId, std::move(first), spec.height, spec.focusable);
			for (auto& row : deps.rows) {
				AddPage(row.id, std::move(row.component), row.height, row.focusable);
			}
			deps.rows.clear();
			AddPage(L"code", std::make_unique<gd::TextBlock>(catalog::Code(static_cast<size_t>(index)), dwriteFactory_, captionFormat_, mutedTextColor_), 54.0f, false);
			buildingPage_ = -1;
		}

''', 'page contents')

cut('''		static const wchar_t* CodeForPage(int index) {''',
    '''		std::vector<std::string> pageIds_;''',
    '''''', 'code + control page')

sub('''			std::vector<std::wstring> items;
			items.reserve(std::size(kPageNames));
			for (const auto* name : kPageNames) {
				items.emplace_back(name);
			}
			auto nav = std::make_unique<gd::ListBox>(std::move(items), dwriteFactory_, bodyFormat_,
				surfaceColor_, accentColor_, outlineColor_, textColor_,
				[this](std::wstring_view name) {
					for (int i = 0; i < PageCount(); ++i) {
						if (name == kPageNames[static_cast<size_t>(i)]) {
							if (pageRequest_) {
								pageRequest_(i);
							}
							else {
								ShowPage(i);
							}
							return;
						}
					}
				});''',
    '''			catalog::CatalogDeps navDeps = MakeCatalogDeps();
			const auto switchPage = navDeps.switchPage;
			std::vector<std::wstring> items;
			items.reserve(catalog::PageCount());
			for (size_t i = 0; i < catalog::PageCount(); ++i) {
				items.emplace_back(catalog::Pages()[i].label);
			}
			auto nav = std::make_unique<gd::ListBox>(std::move(items), dwriteFactory_, bodyFormat_,
				surfaceColor_, accentColor_, outlineColor_, textColor_,
				[switchPage](std::wstring_view name) {
					for (size_t i = 0; i < catalog::PageCount(); ++i) {
						if (name == catalog::Pages()[i].label) {
							switchPage(static_cast<int>(i));
							return;
						}
					}
				});''', 'nav items')

out = txt.replace('\n', '\r\n') if crlf else txt
open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('PATCHED', path)