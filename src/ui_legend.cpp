#include "ui_legend.h"
#include "i18n.h"

namespace ss::ui {

int TypeLegend::HitTest(POINT point) const
{
    for (const auto& hit : hits)
        if (PtInRect(&hit.rect, point)) return hit.group;
    return NoType;
}

void TypeLegend::Draw(HDC dc, RECT area, const LegendStyle& style, const AppConfig& cfg, FolderTypes folder)
{
    hits.clear();
    const auto px = [&](int n) { return MulDiv(n, style.dpi, 96); };
    const int space = area.right - area.left;
    const int moreWidth = px(32), swatch = px(9), pad = px(8), gap = px(5);
    if (space < moreWidth || folder.totals.empty() || !folder.totals.front().disk) return;

    auto old = SelectObject(dc, style.font);
    SetBkMode(dc, TRANSPARENT);
    const auto& rules = cfg.classes.items;
    int width = 0;
    bool pinVisible = false;
    for (const auto& entry : folder.totals)
    {
        if (!entry.disk) break;
        SIZE size{};
        auto label = TypeLabel(entry.group, rules);
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &size);
        int item = 2 * pad + swatch + gap + std::min<int>(px(126), size.cx + px(1));
        const auto next = hits.size() + 1;
        int reserve = next < folder.totals.size() && folder.totals[next].disk ? moreWidth : 0;
        if (width + item + reserve > space)
        {
            hits.push_back({More, {width, area.top, width + moreWidth, area.bottom}});
            width += moreWidth;
            break;
        }
        hits.push_back({entry.group, {width, area.top, width + item, area.bottom}});
        pinVisible |= entry.group == pinned;
        width += item;
    }
    auto fill = [&](RECT r, COLORREF c) {
        SetDCBrushColor(dc, c);
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    };
    for (auto& hit : hits)
    {
        OffsetRect(&hit.rect, area.left + (space - width) / 2, 0);
        auto r = hit.rect;
        ++r.top;
        const bool more = hit.group == More;
        const bool hot = hover == hit.group;
        const bool locked = hit.group == pinned || (more && !pinVisible && pinned != NoType);
        if (hot || locked) fill(r, locked ? style.active : style.hover);
        if (locked) fill({r.left + px(3), r.bottom - px(2), r.right - px(3), r.bottom}, style.accent);
        if (!more)
        {
            int x = r.left + pad, y = (r.top + r.bottom - swatch) / 2;
            fill({x - 1, y - 1, x + swatch + 1, y + swatch + 1}, style.border);
            fill({x, y, x + swatch, y + swatch}, TypeColor(hit.group, rules, cfg.fileColor));
            r.left = x + swatch + gap;
            r.right -= pad - px(1);
        }
        SetTextColor(dc, hot || locked ? style.text : style.dim);
        DrawTextW(dc, more ? L"•••" : TypeLabel(hit.group, rules), -1, &r,
                  (more ? DT_CENTER : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    SelectObject(dc, old);
}

std::wstring TypeLegend::Tip(FolderTypes folder, int64_t disk, const FileClasses& classes) const
{
    using i18n::T;
    if (hover == More) return std::wstring(T(L"type.more")) + L"\n" + T(L"type.hint");
    for (const auto& t : folder.totals)
    {
        if (t.group != hover) continue;
        return std::wstring(TypeLabel(t.group, classes.items)) + L" · " + FmtCount(t.files) +
               T(t.files == 1 ? L"view.status.file" : L"view.status.files") + L" · " +
               FmtSize(t.disk) + L" (" + FmtPercent(t.disk, disk) + L")\n" + T(L"type.hint");
    }
    return {};
}

int TypeLegend::Choose(HWND owner, FolderTypes folder, const FileClasses& classes) const
{
    if (hits.empty() || hits.back().group != More) return NoType;
    HMENU menu = CreatePopupMenu();
    if (!menu) return NoType;
    std::vector<int> groups;
    for (const auto& t : folder.totals)
    {
        if (!t.disk) break;
        std::wstring label = TypeLabel(t.group, classes.items);
        for (size_t i = 0; (i = label.find(L'&', i)) != label.npos; i += 2) label.insert(i, 1, L'&');
        label += L"\t" + FmtSize(t.disk);
        groups.push_back(t.group);
        AppendMenuW(menu, MF_STRING | (t.group == pinned ? MF_CHECKED : 0), groups.size(), label.c_str());
    }
    POINT pt{hits.back().rect.left, hits.back().rect.top};
    ClientToScreen(owner, &pt);
    const UINT choice = TrackPopupMenu(menu, TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                       pt.x, pt.y, 0, owner, nullptr);
    DestroyMenu(menu);
    return choice && choice <= groups.size() ? groups[choice - 1] : NoType;
}

std::wstring TypeFilterTerm(int group, const FileClasses& classes)
{
    if (group == -1) return L":unclassified";
    if (static_cast<size_t>(group) >= classes.items.size()) return {};
    const auto& name = classes.items[group].name;
    if (name.empty() || name.find_first_of(L";\r\n") != name.npos) return {};
    for (const auto& item : classes.items)
        if (&item != &classes.items[group] && !_wcsicmp(item.name.c_str(), name.c_str())) return {};
    return L":class:\"" + name + L"\"";
}

} // namespace ss::ui
