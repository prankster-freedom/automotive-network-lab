#include "profiling/exporters.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace anl::profiling {
namespace {

struct SegmentMeta {
  const char* key;
  const char* label;
  const char* short_label;
  const char* color;
};

constexpr std::array<SegmentMeta, 5> kSegments = {{
    {"T1-T0_transport", "T1-T0 Transport", "T1-T0", "#2563eb"},
    {"T2-T1_ingress", "T2-T1 Ingress", "T2-T1", "#0891b2"},
    {"T3-T2_hal_rate", "T3-T2 HAL/Rate", "T3-T2", "#0d9488"},
    {"T4-T3_ipc", "T4-T3 IPC", "T4-T3", "#d97706"},
    {"T5-T4_scheduler", "T5-T4 Scheduler", "T5-T4", "#7c3aed"},
}};

constexpr const char* kFontFamily =
    "Segoe UI, Hiragino Sans, Yu Gothic UI, Noto Sans CJK JP, sans-serif";

double FiniteOrZero(double v) noexcept { return std::isfinite(v) ? v : 0.0; }

double NonNeg(double v) noexcept { return std::max(0.0, FiniteOrZero(v)); }

std::string EscapeXml(std::string_view input) {
  std::string out;
  out.reserve(input.size() + 16);
  for (const char ch : input) {
    switch (ch) {
      case '&':
        out += "&amp;";
        break;
      case '<':
        out += "&lt;";
        break;
      case '>':
        out += "&gt;";
        break;
      case '"':
        out += "&quot;";
        break;
      case '\'':
        out += "&apos;";
        break;
      default:
        out.push_back(ch);
        break;
    }
  }
  return out;
}

std::string SanitizeInlineText(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  for (const char ch : input) {
    if (ch == '\r' || ch == '\n') {
      out.push_back(' ');
    } else if (ch == '$') {
      out += "USD";
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

std::string SanitizeMermaidLabel(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  for (const char ch : input) {
    if (ch == '"' || ch == '|' || ch == '\r' || ch == '\n') {
      out.push_back(' ');
    } else if (ch == '$') {
      out += "USD";
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

std::string SanitizeMdCell(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  for (const char ch : input) {
    if (ch == '|') {
      out += "\\|";
    } else if (ch == '\r' || ch == '\n') {
      out.push_back(' ');
    } else if (ch == '$') {
      out += "USD";
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

std::string SanitizeYamlScalar(std::string_view input) {
  std::string out;
  out.reserve(input.size() + 4);
  for (const char ch : input) {
    if (ch == '"' || ch == '\\') {
      out.push_back('\'');
    } else if (ch == '\r' || ch == '\n') {
      out.push_back(' ');
    } else if (ch == '$') {
      out += "USD";
    } else {
      out.push_back(ch);
    }
  }
  return out;
}

std::string FormatFixed(double value, int precision) {
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(precision) << FiniteOrZero(value);
  return oss.str();
}

std::string FormatIntWithComma(uint64_t value) {
  const std::string digits = std::to_string(value);
  std::string out;
  out.reserve(digits.size() + digits.size() / 3);
  const std::size_t n = digits.size();
  for (std::size_t i = 0; i < n; ++i) {
    if (i > 0 && ((n - i) % 3 == 0)) {
      out.push_back(',');
    }
    out.push_back(digits[i]);
  }
  return out;
}

std::string FormatLatencyUs(double us) {
  const double v = NonNeg(us);
  if (v >= 1000.0) {
    const double ms = v / 1000.0;
    return FormatFixed(ms, (ms >= 100.0) ? 1 : 2) + " ms";
  }
  if (v >= 10.0) {
    return FormatFixed(v, 1) + " µs";
  }
  if (v > 0.0) {
    return FormatFixed(v, 2) + " µs";
  }
  return "0.0 µs";
}

std::string FormatLatencyUsPlain(double us) {
  const double v = NonNeg(us);
  return FormatFixed(v, 1) + " µs";
}

std::string FormatBytes(uint64_t bytes) {
  if (bytes >= 1024ULL * 1024ULL) {
    return FormatFixed(static_cast<double>(bytes) / (1024.0 * 1024.0), 2) + " MiB";
  }
  if (bytes >= 1024ULL) {
    return FormatFixed(static_cast<double>(bytes) / 1024.0, 1) + " KiB";
  }
  return std::to_string(bytes) + " B";
}

std::string TruncateText(std::string_view input, std::size_t max_bytes) {
  if (input.size() <= max_bytes) {
    return std::string(input);
  }
  return std::string(input.substr(0, max_bytes > 3 ? max_bytes - 3 : max_bytes)) + "...";
}

std::string MakeSafeMermaidId(std::string_view prefix, std::size_t idx) {
  return std::string(prefix) + std::to_string(idx);
}

std::string ResolveTitle(const MetricsSnapshot& snap, const SummaryReportContext& ctx) {
  if (!ctx.title.empty()) {
    return SanitizeInlineText(ctx.title);
  }
  if (!snap.scenario_id.empty()) {
    return SanitizeInlineText(snap.scenario_id + " 計測サマリー");
  }
  return "計測サマリーレポート";
}

std::string ResolveShortTitle(const MetricsSnapshot& snap, const SummaryReportContext& ctx) {
  return TruncateText(ResolveTitle(snap, ctx), 72);
}

std::size_t FindDominantSegmentP99(const MetricsSnapshot& snap, double& out_share_pct) {
  double sum = 0.0;
  std::size_t best_idx = 0;
  double best_val = -1.0;
  for (std::size_t i = 0; i < 5; ++i) {
    const double val = NonNeg(snap.segment_latency[i].p99_us);
    sum += val;
    if (val > best_val) {
      best_val = val;
      best_idx = i;
    }
  }
  out_share_pct = (sum > 0.0 && best_val > 0.0) ? (best_val / sum) * 100.0 : 0.0;
  return best_idx;
}

bool WriteTextFile(const std::string& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    return false;
  }
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  out.flush();
  return out.good();
}

std::string FormatCoord(double v) { return FormatFixed(v, 1); }

}  // namespace

std::string RenderLatencyBreakdownSvg(const MetricsSnapshot& snap,
                                      const SummaryReportContext& ctx) {
  constexpr int kWidth = 960;
  constexpr int kHeight = 540;
  const std::string title = ResolveShortTitle(snap, ctx);
  const std::string subtitle =
      "シナリオ: " + (snap.scenario_id.empty() ? "-" : snap.scenario_id) +
      " / プロファイル: " + (snap.profile_name.empty() ? "-" : snap.profile_name) +
      " / サンプル: " + FormatIntWithComma(snap.sample_count) + " 件";

  std::ostringstream svg;
  svg << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
  svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << kWidth << ' ' << kHeight
      << "\" width=\"" << kWidth << "\" height=\"" << kHeight
      << "\" role=\"img\" aria-label=\"区間別遅延内訳と分位点比較\">\n";
  svg << "<title>" << EscapeXml(title) << " - 区間別遅延内訳と分位点比較</title>\n";
  svg << "<desc>5 区間寄与率スタックバーおよび E2E 全体と各区間の p50 / p90 / p99 / max "
         "比較</desc>\n";

  // 共通カード背景（Light/Dark 両テーマ・PDF 印刷で高コントラスト維持）
  svg << "<rect x=\"1\" y=\"1\" width=\"" << (kWidth - 2) << "\" height=\"" << (kHeight - 2)
      << "\" rx=\"12\" fill=\"#f8fafc\" stroke=\"#cbd5e1\" stroke-width=\"1.5\"/>\n";
  svg << "<text x=\"28\" y=\"34\" font-family=\"" << kFontFamily
      << "\" font-size=\"18\" font-weight=\"700\" fill=\"#0f172a\">"
      << EscapeXml("区間別遅延内訳と分位点比較") << "</text>\n";
  svg << "<text x=\"28\" y=\"54\" font-family=\"" << kFontFamily
      << "\" font-size=\"12\" fill=\"#475569\">" << EscapeXml(subtitle) << "</text>\n";

  // 上段パネル: p50 / p99 寄与率 100% スタック棒グラフ
  svg << "<rect x=\"24\" y=\"70\" width=\"912\" height=\"148\" rx=\"8\" fill=\"#ffffff\" "
         "stroke=\"#e2e8f0\"/>\n";
  svg << "<text x=\"40\" y=\"94\" font-family=\"" << kFontFamily
      << "\" font-size=\"14\" font-weight=\"600\" fill=\"#0f172a\">"
      << "5 区間 遅延寄与率（合計比 100%）</text>\n";

  for (std::size_t i = 0; i < 5; ++i) {
    const int lx = 40 + static_cast<int>(i) * 176;
    svg << "<rect x=\"" << lx << "\" y=\"107\" width=\"12\" height=\"12\" rx=\"2\" fill=\""
        << kSegments[i].color << "\"/>\n";
    svg << "<text x=\"" << (lx + 18) << "\" y=\"117\" font-family=\"" << kFontFamily
        << "\" font-size=\"11\" fill=\"#334155\">" << EscapeXml(kSegments[i].label) << "</text>\n";
  }

  auto draw_stack_row = [&](const char* row_label, double y, const std::array<double, 5>& values) {
    double sum = 0.0;
    for (double v : values) {
      sum += NonNeg(v);
    }
    svg << "<text x=\"40\" y=\"" << FormatCoord(y + 16.0) << "\" font-family=\"" << kFontFamily
        << "\" font-size=\"12\" font-weight=\"600\" fill=\"#1e293b\">" << EscapeXml(row_label)
        << "</text>\n";
    constexpr double kBarX = 160.0;
    constexpr double kBarW = 740.0;
    constexpr double kBarH = 24.0;
    svg << "<rect x=\"" << FormatCoord(kBarX) << "\" y=\"" << FormatCoord(y) << "\" width=\""
        << FormatCoord(kBarW) << "\" height=\"" << FormatCoord(kBarH)
        << "\" rx=\"4\" fill=\"#f1f5f9\"/>\n";
    if (sum <= 0.0) {
      svg << "<text x=\"" << FormatCoord(kBarX + kBarW * 0.5) << "\" y=\"" << FormatCoord(y + 16.0)
          << "\" text-anchor=\"middle\" font-family=\"" << kFontFamily
          << "\" font-size=\"11\" fill=\"#64748b\">計測値 0（データなし）</text>\n";
      return;
    }
    double cur_x = kBarX;
    for (std::size_t i = 0; i < 5; ++i) {
      const double v = NonNeg(values[i]);
      if (v <= 0.0) {
        continue;
      }
      const double pct = (v / sum) * 100.0;
      const double seg_w = (v / sum) * kBarW;
      svg << "<rect x=\"" << FormatCoord(cur_x) << "\" y=\"" << FormatCoord(y) << "\" width=\""
          << FormatCoord(std::max(1.0, seg_w)) << "\" height=\"" << FormatCoord(kBarH)
          << "\" fill=\"" << kSegments[i].color << "\"><title>" << EscapeXml(kSegments[i].label)
          << ": " << EscapeXml(FormatLatencyUs(v)) << " (" << FormatFixed(pct, 1)
          << "%)</title></rect>\n";
      if (pct >= 8.0) {
        svg << "<text x=\"" << FormatCoord(cur_x + seg_w * 0.5) << "\" y=\""
            << FormatCoord(y + 16.0) << "\" text-anchor=\"middle\" font-family=\"" << kFontFamily
            << "\" font-size=\"11\" font-weight=\"600\" fill=\"#ffffff\">" << FormatFixed(pct, 1)
            << "%</text>\n";
      }
      cur_x += seg_w;
    }
  };

  std::array<double, 5> p50_vals{};
  std::array<double, 5> p99_vals{};
  for (std::size_t i = 0; i < 5; ++i) {
    p50_vals[i] = NonNeg(snap.segment_latency[i].p50_us);
    p99_vals[i] = NonNeg(snap.segment_latency[i].p99_us);
  }
  draw_stack_row("p50 寄与率", 134.0, p50_vals);
  draw_stack_row("p99 寄与率", 172.0, p99_vals);

  // 下段パネル: 全体 + 5 区間 分位点横棒グラフ（自動線形/対数切替）
  svg << "<rect x=\"24\" y=\"232\" width=\"912\" height=\"286\" rx=\"8\" fill=\"#ffffff\" "
         "stroke=\"#e2e8f0\"/>\n";

  double max_val = NonNeg(snap.total_latency.max_us);
  double min_pos = max_val > 0.0 ? max_val : 1.0;
  bool found_pos = false;
  auto inspect_stats = [&](const LatencyStatsUs& st) {
    const std::array<double, 4> cand = {st.p50_us, st.p90_us, st.p99_us, st.max_us};
    for (double c : cand) {
      const double v = NonNeg(c);
      if (v > max_val) {
        max_val = v;
      }
      if (v > 0.0 && (!found_pos || v < min_pos)) {
        min_pos = v;
        found_pos = true;
      }
    }
  };
  inspect_stats(snap.total_latency);
  for (std::size_t i = 0; i < 5; ++i) {
    inspect_stats(snap.segment_latency[i]);
  }
  const bool use_log = found_pos && max_val > 0.0 && (max_val / std::max(min_pos, 0.1)) > 25.0;
  const double log_min = use_log ? std::floor(std::log10(std::max(min_pos, 1.0))) : 0.0;
  const double log_max =
      use_log ? std::ceil(std::log10(std::max(max_val, 10.0))) : std::max(max_val * 1.1, 1.0);
  const double log_span = std::max(log_max - log_min, 1.0);

  constexpr double kPlotX = 188.0;
  constexpr double kPlotW = 496.0;
  auto map_x = [&](double val) -> double {
    const double v = NonNeg(val);
    if (v <= 0.0 || max_val <= 0.0) {
      return 0.0;
    }
    if (use_log) {
      const double lv =
          std::clamp(std::log10(std::max(v, std::pow(10.0, log_min))), log_min, log_max);
      return ((lv - log_min) / log_span) * kPlotW;
    }
    return std::clamp(v / log_max, 0.0, 1.0) * kPlotW;
  };

  svg << "<text x=\"40\" y=\"256\" font-family=\"" << kFontFamily
      << "\" font-size=\"14\" font-weight=\"600\" fill=\"#0f172a\">"
      << EscapeXml(std::string("全体・区間別 分位点（") + (use_log ? "対数軸" : "線形軸") +
                   "）</text>\n");

  // 凡例
  svg << "<rect x=\"380\" y=\"245\" width=\"10\" height=\"10\" rx=\"2\" fill=\"#2563eb\"/>\n";
  svg << "<text x=\"395\" y=\"254\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">p50</text>\n";
  svg << "<rect x=\"432\" y=\"245\" width=\"10\" height=\"10\" rx=\"2\" fill=\"#0891b2\"/>\n";
  svg << "<text x=\"447\" y=\"254\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">p90</text>\n";
  svg << "<rect x=\"484\" y=\"245\" width=\"10\" height=\"10\" rx=\"2\" fill=\"#d97706\"/>\n";
  svg << "<text x=\"499\" y=\"254\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">p99</text>\n";
  svg << "<line x1=\"538\" y1=\"243\" x2=\"538\" y2=\"257\" stroke=\"#dc2626\" "
         "stroke-width=\"2.5\"/>\n";
  svg << "<text x=\"545\" y=\"254\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">max</text>\n";

  svg << "<text x=\"40\" y=\"275\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" font-weight=\"600\" fill=\"#475569\">区間</text>\n";
  svg << "<text x=\"916\" y=\"275\" text-anchor=\"end\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" font-weight=\"600\" fill=\"#475569\">p50 / p99 / max</text>\n";

  // 垂直グリッド
  if (use_log) {
    const int start_e = static_cast<int>(log_min);
    const int end_e = static_cast<int>(log_max);
    for (int e = start_e; e <= end_e; ++e) {
      const double tick_val = std::pow(10.0, static_cast<double>(e));
      const double gx = kPlotX + ((static_cast<double>(e) - log_min) / log_span) * kPlotW;
      svg << "<line x1=\"" << FormatCoord(gx) << "\" y1=\"282\" x2=\"" << FormatCoord(gx)
          << "\" y2=\"486\" stroke=\"#e2e8f0\" stroke-width=\"1\"/>\n";
      svg << "<text x=\"" << FormatCoord(gx) << "\" y=\"502\" text-anchor=\"middle\" "
          << "font-family=\"" << kFontFamily << "\" font-size=\"10\" fill=\"#64748b\">"
          << EscapeXml(FormatLatencyUs(tick_val)) << "</text>\n";
    }
  } else {
    for (int t = 0; t <= 4; ++t) {
      const double frac = static_cast<double>(t) / 4.0;
      const double gx = kPlotX + frac * kPlotW;
      const double tick_val = frac * log_max;
      svg << "<line x1=\"" << FormatCoord(gx) << "\" y1=\"282\" x2=\"" << FormatCoord(gx)
          << "\" y2=\"486\" stroke=\"#e2e8f0\" stroke-width=\"1\"/>\n";
      svg << "<text x=\"" << FormatCoord(gx) << "\" y=\"502\" text-anchor=\"middle\" "
          << "font-family=\"" << kFontFamily << "\" font-size=\"10\" fill=\"#64748b\">"
          << EscapeXml(FormatLatencyUs(tick_val)) << "</text>\n";
    }
  }

  auto draw_quant_row = [&](std::size_t row_idx, const char* label, const LatencyStatsUs& st,
                            bool is_total) {
    const double ry = 286.0 + static_cast<double>(row_idx) * 33.0;
    if (is_total) {
      svg << "<rect x=\"36\" y=\"" << FormatCoord(ry - 2.0) << "\" width=\"888\" height=\"30\" "
          << "rx=\"4\" fill=\"#f1f5f9\"/>\n";
    }
    svg << "<text x=\"44\" y=\"" << FormatCoord(ry + 17.0) << "\" font-family=\"" << kFontFamily
        << "\" font-size=\"12\" font-weight=\"" << (is_total ? "700" : "500")
        << "\" fill=\"#0f172a\">" << EscapeXml(label) << "</text>\n";

    const double w50 = map_x(st.p50_us);
    const double w90 = map_x(st.p90_us);
    const double w99 = map_x(st.p99_us);
    const double x_max = kPlotX + map_x(st.max_us);

    if (w50 > 0.0) {
      svg << "<rect x=\"" << FormatCoord(kPlotX) << "\" y=\"" << FormatCoord(ry + 2.0)
          << "\" width=\"" << FormatCoord(std::max(2.0, w50))
          << "\" height=\"6\" rx=\"2\" fill=\"#2563eb\"/>\n";
    }
    if (w90 > 0.0) {
      svg << "<rect x=\"" << FormatCoord(kPlotX) << "\" y=\"" << FormatCoord(ry + 10.0)
          << "\" width=\"" << FormatCoord(std::max(2.0, w90))
          << "\" height=\"6\" rx=\"2\" fill=\"#0891b2\"/>\n";
    }
    if (w99 > 0.0) {
      svg << "<rect x=\"" << FormatCoord(kPlotX) << "\" y=\"" << FormatCoord(ry + 18.0)
          << "\" width=\"" << FormatCoord(std::max(2.0, w99))
          << "\" height=\"6\" rx=\"2\" fill=\"#d97706\"/>\n";
    }
    if (NonNeg(st.max_us) > 0.0) {
      svg << "<line x1=\"" << FormatCoord(x_max) << "\" y1=\"" << FormatCoord(ry + 1.0)
          << "\" x2=\"" << FormatCoord(x_max) << "\" y2=\"" << FormatCoord(ry + 25.0)
          << "\" stroke=\"#dc2626\" stroke-width=\"2.5\"/>\n";
    }

    const std::string stats_txt = FormatLatencyUs(st.p50_us) + " / " + FormatLatencyUs(st.p99_us) +
                                  " / " + FormatLatencyUs(st.max_us);
    svg << "<text x=\"916\" y=\"" << FormatCoord(ry + 17.0)
        << "\" text-anchor=\"end\" font-family=\"Consolas, Menlo, monospace\" "
        << "font-size=\"11\" fill=\"#1e293b\">" << EscapeXml(stats_txt) << "</text>\n";
  };

  draw_quant_row(0, "全体 (T5-T0)", snap.total_latency, true);
  for (std::size_t i = 0; i < 5; ++i) {
    draw_quant_row(i + 1, kSegments[i].label, snap.segment_latency[i], false);
  }

  svg << "</svg>\n";
  return svg.str();
}

std::string RenderLatencyCcdfSvg(const MetricsSnapshot& snap, const SummaryReportContext& ctx) {
  constexpr int kWidth = 960;
  constexpr int kHeight = 440;
  const std::string title = ResolveShortTitle(snap, ctx);
  const std::string subtitle =
      "IQR: " + FormatLatencyUs(snap.total_latency.iqr_us) +
      " / RFC 3550 Jitter: " + FormatLatencyUs(snap.total_latency.rfc3550_jitter_us) +
      " / Deadline: " + (snap.deadline_us > 0.0 ? FormatLatencyUs(snap.deadline_us) : "未設定");

  std::ostringstream svg;
  svg << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
  svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << kWidth << ' ' << kHeight
      << "\" width=\"" << kWidth << "\" height=\"" << kHeight
      << "\" role=\"img\" aria-label=\"遅延分布ヒストグラムとCCDFテール曲線\">\n";
  svg << "<title>" << EscapeXml(title) << " - 遅延分布ヒストグラムと CCDF テール曲線</title>\n";
  svg << "<desc>12 バケット遅延ヒストグラム（左）および対数縦軸 CCDF 超過確率曲線（右）</desc>\n";

  svg << "<rect x=\"1\" y=\"1\" width=\"" << (kWidth - 2) << "\" height=\"" << (kHeight - 2)
      << "\" rx=\"12\" fill=\"#f8fafc\" stroke=\"#cbd5e1\" stroke-width=\"1.5\"/>\n";
  svg << "<text x=\"28\" y=\"34\" font-family=\"" << kFontFamily
      << "\" font-size=\"18\" font-weight=\"700\" fill=\"#0f172a\">"
      << EscapeXml("遅延分布ヒストグラムと CCDF テール曲線") << "</text>\n";
  svg << "<text x=\"28\" y=\"54\" font-family=\"" << kFontFamily
      << "\" font-size=\"12\" fill=\"#475569\">" << EscapeXml(subtitle) << "</text>\n";

  // 左パネル: ヒストグラム
  svg << "<rect x=\"24\" y=\"70\" width=\"446\" height=\"346\" rx=\"8\" fill=\"#ffffff\" "
         "stroke=\"#e2e8f0\"/>\n";
  svg << "<text x=\"40\" y=\"96\" font-family=\"" << kFontFamily
      << "\" font-size=\"14\" font-weight=\"600\" fill=\"#0f172a\">"
      << "遅延ヒストグラム（件数・累積 %）</text>\n";

  // 右パネル: CCDF 対数縦軸
  svg << "<rect x=\"490\" y=\"70\" width=\"446\" height=\"346\" rx=\"8\" fill=\"#ffffff\" "
         "stroke=\"#e2e8f0\"/>\n";
  svg << "<text x=\"506\" y=\"96\" font-family=\"" << kFontFamily
      << "\" font-size=\"14\" font-weight=\"600\" fill=\"#0f172a\">"
      << "CCDF 超過確率（対数縦軸）</text>\n";

  const bool has_hist = !snap.latency_histogram.empty() && snap.sample_count > 0;
  if (!has_hist) {
    svg << "<text x=\"247\" y=\"250\" text-anchor=\"middle\" font-family=\"" << kFontFamily
        << "\" font-size=\"13\" fill=\"#64748b\">計測サンプルなし（ヒストグラム空）</text>\n";
    svg << "<text x=\"713\" y=\"250\" text-anchor=\"middle\" font-family=\"" << kFontFamily
        << "\" font-size=\"13\" fill=\"#64748b\">計測サンプルなし（CCDF 空）</text>\n";
    svg << "</svg>\n";
    return svg.str();
  }

  double x_min = NonNeg(snap.total_latency.min_us);
  double x_max = std::max(NonNeg(snap.total_latency.max_us),
                          NonNeg(snap.latency_histogram.back().upper_bound_us));
  if (x_max <= x_min) {
    const double pad = std::max(1.0, x_max * 0.05);
    x_min = std::max(0.0, x_min - pad);
    x_max = x_max + pad;
  }
  const double x_span = std::max(x_max - x_min, 1.0);

  // --- 左パネルプロット ---
  constexpr double kLPx = 72.0;
  constexpr double kLPy = 118.0;
  constexpr double kLPw = 342.0;
  constexpr double kLPh = 224.0;
  uint64_t max_count = 1;
  for (const auto& b : snap.latency_histogram) {
    max_count = std::max(max_count, b.count);
  }

  svg << "<rect x=\"" << FormatCoord(kLPx) << "\" y=\"" << FormatCoord(kLPy) << "\" width=\""
      << FormatCoord(kLPw) << "\" height=\"" << FormatCoord(kLPh)
      << "\" fill=\"#f8fafc\" stroke=\"#cbd5e1\"/>\n";
  for (int g = 0; g <= 4; ++g) {
    const double frac = static_cast<double>(g) / 4.0;
    const double gy = kLPy + kLPh - frac * kLPh;
    const uint64_t tick_c =
        static_cast<uint64_t>(std::llround(frac * static_cast<double>(max_count)));
    svg << "<line x1=\"" << FormatCoord(kLPx) << "\" y1=\"" << FormatCoord(gy) << "\" x2=\""
        << FormatCoord(kLPx + kLPw) << "\" y2=\"" << FormatCoord(gy)
        << "\" stroke=\"#e2e8f0\" stroke-width=\"1\"/>\n";
    svg << "<text x=\"" << FormatCoord(kLPx - 6.0) << "\" y=\"" << FormatCoord(gy + 4.0)
        << "\" text-anchor=\"end\" font-family=\"" << kFontFamily
        << "\" font-size=\"10\" fill=\"#64748b\">" << tick_c << "</text>\n";
    svg << "<text x=\"" << FormatCoord(kLPx + kLPw + 6.0) << "\" y=\"" << FormatCoord(gy + 4.0)
        << "\" font-family=\"" << kFontFamily << "\" font-size=\"10\" fill=\"#0f766e\">" << (g * 25)
        << "%</text>\n";
  }

  const std::size_t n_buckets = snap.latency_histogram.size();
  const double bin_w = kLPw / static_cast<double>(n_buckets);
  std::ostringstream cum_pts;
  for (std::size_t i = 0; i < n_buckets; ++i) {
    const auto& b = snap.latency_histogram[i];
    const double bh = (static_cast<double>(b.count) / static_cast<double>(max_count)) * kLPh;
    const double bx = kLPx + static_cast<double>(i) * bin_w + 2.0;
    const double bw = std::max(4.0, bin_w - 4.0);
    const double by = kLPy + kLPh - bh;
    if (b.count > 0) {
      svg << "<rect x=\"" << FormatCoord(bx) << "\" y=\"" << FormatCoord(by) << "\" width=\""
          << FormatCoord(bw) << "\" height=\"" << FormatCoord(bh)
          << "\" rx=\"2\" fill=\"#3b82f6\" fill-opacity=\"0.85\"><title>上限 "
          << EscapeXml(FormatLatencyUs(b.upper_bound_us)) << ": " << b.count << " 件 (累積 "
          << FormatFixed(b.cumulative_pct, 1) << "%)</title></rect>\n";
    }
    const double cx = kLPx + (static_cast<double>(i) + 0.5) * bin_w;
    const double cy =
        kLPy + kLPh - (std::clamp(FiniteOrZero(b.cumulative_pct), 0.0, 100.0) / 100.0) * kLPh;
    if (i > 0) {
      cum_pts << ' ';
    }
    cum_pts << FormatCoord(cx) << ',' << FormatCoord(cy);
  }
  svg << "<polyline fill=\"none\" stroke=\"#0f766e\" stroke-width=\"2\" points=\"" << cum_pts.str()
      << "\"/>\n";

  // p50 / p99 参照線（左パネル、近接時はラベル統合で重なり防止）
  const double vx50 =
      kLPx + std::clamp((NonNeg(snap.total_latency.p50_us) - x_min) / x_span, 0.0, 1.0) * kLPw;
  const double vx99 =
      kLPx + std::clamp((NonNeg(snap.total_latency.p99_us) - x_min) / x_span, 0.0, 1.0) * kLPw;
  svg << "<line x1=\"" << FormatCoord(vx50) << "\" y1=\"" << FormatCoord(kLPy) << "\" x2=\""
      << FormatCoord(vx50) << "\" y2=\"" << FormatCoord(kLPy + kLPh)
      << "\" stroke=\"#2563eb\" stroke-width=\"1.5\" stroke-dasharray=\"4 3\"/>\n";
  svg << "<line x1=\"" << FormatCoord(vx99) << "\" y1=\"" << FormatCoord(kLPy) << "\" x2=\""
      << FormatCoord(vx99) << "\" y2=\"" << FormatCoord(kLPy + kLPh)
      << "\" stroke=\"#d97706\" stroke-width=\"1.5\" stroke-dasharray=\"4 3\"/>\n";
  if (std::abs(vx99 - vx50) < 32.0) {
    const double mid = std::clamp((vx50 + vx99) * 0.5, kLPx + 28.0, kLPx + kLPw - 28.0);
    svg << "<text x=\"" << FormatCoord(mid) << "\" y=\"" << FormatCoord(kLPy - 5.0)
        << "\" text-anchor=\"middle\" font-family=\"" << kFontFamily
        << "\" font-size=\"10\" font-weight=\"600\" fill=\"#334155\">p50 / p99</text>\n";
  } else {
    svg << "<text x=\"" << FormatCoord(std::clamp(vx50, kLPx + 14.0, kLPx + kLPw - 14.0))
        << "\" y=\"" << FormatCoord(kLPy - 5.0) << "\" text-anchor=\"middle\" font-family=\""
        << kFontFamily << "\" font-size=\"10\" font-weight=\"600\" fill=\"#2563eb\">p50</text>\n";
    svg << "<text x=\"" << FormatCoord(std::clamp(vx99, kLPx + 14.0, kLPx + kLPw - 14.0))
        << "\" y=\"" << FormatCoord(kLPy - 5.0) << "\" text-anchor=\"middle\" font-family=\""
        << kFontFamily << "\" font-size=\"10\" font-weight=\"600\" fill=\"#d97706\">p99</text>\n";
  }

  svg << "<text x=\"" << FormatCoord(kLPx) << "\" y=\"" << FormatCoord(kLPy + kLPh + 18.0)
      << "\" font-family=\"" << kFontFamily << "\" font-size=\"10\" fill=\"#475569\">"
      << EscapeXml(FormatLatencyUs(x_min)) << "</text>\n";
  svg << "<text x=\"" << FormatCoord(kLPx + kLPw * 0.5) << "\" y=\""
      << FormatCoord(kLPy + kLPh + 18.0) << "\" text-anchor=\"middle\" font-family=\""
      << kFontFamily << "\" font-size=\"10\" fill=\"#475569\">"
      << EscapeXml(FormatLatencyUs((x_min + x_max) * 0.5)) << "</text>\n";
  svg << "<text x=\"" << FormatCoord(kLPx + kLPw) << "\" y=\"" << FormatCoord(kLPy + kLPh + 18.0)
      << "\" text-anchor=\"end\" font-family=\"" << kFontFamily
      << "\" font-size=\"10\" fill=\"#475569\">" << EscapeXml(FormatLatencyUs(x_max))
      << "</text>\n";

  // 左パネル凡例
  svg << "<rect x=\"48\" y=\"380\" width=\"11\" height=\"11\" rx=\"2\" fill=\"#3b82f6\"/>\n";
  svg << "<text x=\"64\" y=\"390\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">サンプル件数（左軸）</text>\n";
  svg << "<line x1=\"204\" y1=\"386\" x2=\"224\" y2=\"386\" stroke=\"#0f766e\" "
         "stroke-width=\"2\"/>\n";
  svg << "<text x=\"230\" y=\"390\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">累積割合 %（右軸）</text>\n";

  // --- 右パネルプロット: 対数縦軸 CCDF (0.01% 〜 100%) ---
  constexpr double kRPx = 548.0;
  constexpr double kRPy = 118.0;
  constexpr double kRPw = 366.0;
  constexpr double kRPh = 224.0;
  auto map_ccdf_y = [&](double pct) -> double {
    const double clamped = std::clamp(FiniteOrZero(pct), 0.01, 100.0);
    // log10(100) = 2.0 -> top, log10(0.01) = -2.0 -> bottom (span = 4.0)
    const double frac = (2.0 - std::log10(clamped)) / 4.0;
    return kRPy + frac * kRPh;
  };
  auto map_rx = [&](double val_us) -> double {
    return kRPx + std::clamp((NonNeg(val_us) - x_min) / x_span, 0.0, 1.0) * kRPw;
  };

  svg << "<rect x=\"" << FormatCoord(kRPx) << "\" y=\"" << FormatCoord(kRPy) << "\" width=\""
      << FormatCoord(kRPw) << "\" height=\"" << FormatCoord(kRPh)
      << "\" fill=\"#f8fafc\" stroke=\"#cbd5e1\"/>\n";

  const std::array<double, 5> y_ticks = {100.0, 10.0, 1.0, 0.1, 0.01};
  const std::array<const char*, 5> y_labels = {"100%", "10%", "1%", "0.1%", "0.01%"};
  for (std::size_t i = 0; i < y_ticks.size(); ++i) {
    const double gy = map_ccdf_y(y_ticks[i]);
    svg << "<line x1=\"" << FormatCoord(kRPx) << "\" y1=\"" << FormatCoord(gy) << "\" x2=\""
        << FormatCoord(kRPx + kRPw) << "\" y2=\"" << FormatCoord(gy)
        << "\" stroke=\"#e2e8f0\" stroke-width=\"1\"/>\n";
    svg << "<text x=\"" << FormatCoord(kRPx - 6.0) << "\" y=\"" << FormatCoord(gy + 4.0)
        << "\" text-anchor=\"end\" font-family=\"" << kFontFamily
        << "\" font-size=\"10\" fill=\"#64748b\">" << y_labels[i] << "</text>\n";
  }

  // ヒストグラム由来 CCDF 曲線
  std::ostringstream ccdf_pts;
  ccdf_pts << FormatCoord(map_rx(x_min)) << ',' << FormatCoord(map_ccdf_y(100.0));
  for (const auto& b : snap.latency_histogram) {
    const double pct = std::max(0.01, FiniteOrZero(b.ccdf_pct));
    ccdf_pts << ' ' << FormatCoord(map_rx(b.upper_bound_us)) << ',' << FormatCoord(map_ccdf_y(pct));
  }
  svg << "<polyline fill=\"none\" stroke=\"#7c3aed\" stroke-width=\"2.3\" points=\""
      << ccdf_pts.str() << "\"/>\n";

  // 分位点マーカー
  struct QMarker {
    double val_us;
    double tail_pct;
    const char* color;
    const char* label;
  };
  const std::array<QMarker, 5> markers = {{
      {snap.total_latency.p50_us, 50.0, "#2563eb", "p50"},
      {snap.total_latency.p90_us, 10.0, "#0891b2", "p90"},
      {snap.total_latency.p95_us, 5.0, "#0d9488", "p95"},
      {snap.total_latency.p99_us, 1.0, "#d97706", "p99"},
      {snap.total_latency.p999_us, 0.1, "#dc2626", "p99.9"},
  }};
  for (const auto& mk : markers) {
    const double mx = map_rx(mk.val_us);
    const double my = map_ccdf_y(mk.tail_pct);
    svg << "<circle cx=\"" << FormatCoord(mx) << "\" cy=\"" << FormatCoord(my)
        << "\" r=\"4\" fill=\"" << mk.color << "\" stroke=\"#ffffff\" stroke-width=\"1.2\"><title>"
        << mk.label << ": " << EscapeXml(FormatLatencyUs(mk.val_us)) << " (超過 "
        << FormatFixed(mk.tail_pct, 1) << "%)</title></circle>\n";
  }

  // Deadline 表示
  if (snap.deadline_us > 0.0) {
    const bool pass = (snap.total_latency.p99_us <= snap.deadline_us);
    if (snap.deadline_us >= x_min && snap.deadline_us <= x_max) {
      const double dx = map_rx(snap.deadline_us);
      svg << "<line x1=\"" << FormatCoord(dx) << "\" y1=\"" << FormatCoord(kRPy) << "\" x2=\""
          << FormatCoord(dx) << "\" y2=\"" << FormatCoord(kRPy + kRPh)
          << "\" stroke=\"#dc2626\" stroke-width=\"1.8\" stroke-dasharray=\"5 3\"/>\n";
      svg << "<text x=\"" << FormatCoord(std::clamp(dx, kRPx + 30.0, kRPx + kRPw - 30.0))
          << "\" y=\"" << FormatCoord(kRPy - 5.0) << "\" text-anchor=\"middle\" font-family=\""
          << kFontFamily
          << "\" font-size=\"10\" font-weight=\"700\" fill=\"#dc2626\">Deadline</text>\n";
    } else {
      const std::string badge =
          "Deadline " + FormatLatencyUs(snap.deadline_us) + (pass ? " (PASS)" : " (FAIL)");
      const char* badge_bg = pass ? "#dcfce7" : "#fee2e2";
      const char* badge_fg = pass ? "#166534" : "#991b1b";
      const char* badge_bd = pass ? "#86efac" : "#fca5a5";
      svg << "<rect x=\"700\" y=\"79\" width=\"214\" height=\"24\" rx=\"12\" fill=\"" << badge_bg
          << "\" stroke=\"" << badge_bd << "\"/>\n";
      svg << "<text x=\"807\" y=\"95\" text-anchor=\"middle\" font-family=\"" << kFontFamily
          << "\" font-size=\"10.5\" font-weight=\"600\" fill=\"" << badge_fg << "\">"
          << EscapeXml(badge) << "</text>\n";
    }
  }

  svg << "<text x=\"" << FormatCoord(kRPx) << "\" y=\"" << FormatCoord(kRPy + kRPh + 18.0)
      << "\" font-family=\"" << kFontFamily << "\" font-size=\"10\" fill=\"#475569\">"
      << EscapeXml(FormatLatencyUs(x_min)) << "</text>\n";
  svg << "<text x=\"" << FormatCoord(kRPx + kRPw * 0.5) << "\" y=\""
      << FormatCoord(kRPy + kRPh + 18.0) << "\" text-anchor=\"middle\" font-family=\""
      << kFontFamily << "\" font-size=\"10\" fill=\"#475569\">"
      << EscapeXml(FormatLatencyUs((x_min + x_max) * 0.5)) << "</text>\n";
  svg << "<text x=\"" << FormatCoord(kRPx + kRPw) << "\" y=\"" << FormatCoord(kRPy + kRPh + 18.0)
      << "\" text-anchor=\"end\" font-family=\"" << kFontFamily
      << "\" font-size=\"10\" fill=\"#475569\">" << EscapeXml(FormatLatencyUs(x_max))
      << "</text>\n";

  // 右パネル凡例
  svg << "<line x1=\"510\" y1=\"386\" x2=\"530\" y2=\"386\" stroke=\"#7c3aed\" "
         "stroke-width=\"2.3\"/>\n";
  svg << "<text x=\"536\" y=\"390\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">CCDF 超過確率（ヒストグラム）</text>\n";
  svg << "<circle cx=\"746\" cy=\"386\" r=\"4\" fill=\"#d97706\"/>\n";
  svg << "<text x=\"756\" y=\"390\" font-family=\"" << kFontFamily
      << "\" font-size=\"11\" fill=\"#334155\">分位点（p50〜p99.9）</text>\n";

  svg << "</svg>\n";
  return svg.str();
}

std::string RenderSummaryMarkdown(const MetricsSnapshot& snap, const SummaryReportContext& ctx,
                                  std::string_view breakdown_svg_rel,
                                  std::string_view ccdf_svg_rel) {
  const std::string title = ResolveTitle(snap, ctx);
  const std::string subtitle = "シナリオ: " + SanitizeYamlScalar(snap.scenario_id) +
                               " / プロファイル: " + SanitizeYamlScalar(snap.profile_name);
  const bool has_deadline = (snap.deadline_us > 0.0);
  const bool p99_ok = !has_deadline || (snap.total_latency.p99_us <= snap.deadline_us);
  const bool loss_ok = (snap.loss_rate <= ctx.max_loss_rate_threshold);
  const bool overall_pass = (snap.sample_count > 0) && p99_ok && loss_ok;
  const char* verdict = overall_pass ? "PASS" : (snap.sample_count == 0 ? "NO DATA" : "FAIL");

  double dom_share = 0.0;
  const std::size_t dom_idx = FindDominantSegmentP99(snap, dom_share);
  const char* dom_label = (dom_share > 0.0) ? kSegments[dom_idx].label : "なし";

  std::ostringstream md;
  md << "---\n";
  md << "title: \"" << SanitizeYamlScalar(title) << "\"\n";
  md << "subtitle: \"" << subtitle << "\"\n";
  md << "description: \"E2E 6 境界レイテンシ・スループット・CCDF テール分布の計測サマリー\"\n";
  md << "tags: [\"profiling\", \"" << SanitizeYamlScalar(snap.profile_name) << "\"]\n";
  md << "---\n\n";

  md << "# " << title << "\n\n";
  if (!ctx.back_link_md.empty()) {
    md << "[← 全シナリオ横断サマリーへ戻る](" << ctx.back_link_md << ")\n\n";
  }
  if (!ctx.description.empty()) {
    md << SanitizeInlineText(ctx.description) << "\n\n";
  }
  md << "- ラン ID: `" << SanitizeInlineText(snap.run_id) << "` / シナリオ ID: `"
     << SanitizeInlineText(snap.scenario_id) << "` / プロファイル: `"
     << SanitizeInlineText(snap.profile_name) << "`\n";
  if (!ctx.use_case.empty()) {
    md << "- ユースケース: `" << SanitizeInlineText(ctx.use_case) << "`";
    if (!ctx.topology_kind.empty()) {
      md << " / トポロジ種別: `" << SanitizeInlineText(ctx.topology_kind) << "`";
    }
    md << "\n";
  }
  md << "\n";

  // Lucivo Visual モード 4 列 KPI メトリクス・カード昇格セクション（4 項目・各 80 字以内）
  md << "## エグゼクティブ KPI\n\n";
  md << "- **" << FormatLatencyUs(snap.total_latency.p99_us)
     << " ★**: E2E p99 遅延（p50: " << FormatLatencyUs(snap.total_latency.p50_us)
     << " / max: " << FormatLatencyUs(snap.total_latency.max_us) << "）\n";
  md << "- **" << verdict << "（超過 " << snap.deadline_miss_count << " 件）**: デッドライン "
     << (has_deadline ? FormatLatencyUs(snap.deadline_us) : "未設定") << " / ロス率 "
     << FormatFixed(snap.loss_rate * 100.0, 2) << "%\n";
  md << "- **" << FormatFixed(snap.messages_per_sec, 1) << " msg/s**: 有効帯域 "
     << FormatFixed(snap.effective_payload_mbps, 3) << " Mbps / 計測時間 "
     << FormatFixed(snap.duration_sec * 1000.0, 1) << " ms\n";
  md << "- **" << dom_label << "（" << FormatFixed(dom_share, 1)
     << "%）**: p99 最大寄与区間 / 有効 " << FormatIntWithComma(snap.sample_count) << " 件\n\n";

  // 解説＋Mermaid 1 図（Lucivo Visual モードで左右 2 段組みに自動昇格）
  md << "## 6 境界パイプラインとトポロジ経路\n\n";
  md << "送信端 `T0` から受信アプリケーションコールバック `T5` までの 5 区間に、"
     << "各区間の実測 `p50` / `p99` 遅延を対応付けています。" << "最大寄与区間は `" << dom_label
     << "`（p99 比 " << FormatFixed(dom_share, 1) << "%）です。\n\n";

  md << "```mermaid\n";
  md << "flowchart LR\n";
  if (!ctx.nodes.empty() && !ctx.links.empty()) {
    md << "  subgraph sgTopo[\"トポロジ構成\"]\n";
    for (std::size_t i = 0; i < ctx.nodes.size(); ++i) {
      const auto& n = ctx.nodes[i];
      const std::string lbl = SanitizeMermaidLabel(n.id) + "<br/>" +
                              SanitizeMermaidLabel(n.protocol_id.empty() ? n.role : n.protocol_id);
      md << "    " << MakeSafeMermaidId("nd", i) << "[\"" << lbl << "\"]\n";
    }
    auto find_node_idx = [&](const std::string& id) -> int {
      for (std::size_t i = 0; i < ctx.nodes.size(); ++i) {
        if (ctx.nodes[i].id == id) {
          return static_cast<int>(i);
        }
      }
      return -1;
    };
    for (const auto& l : ctx.links) {
      const int si = find_node_idx(l.source);
      const int ti = find_node_idx(l.target);
      if (si >= 0 && ti >= 0) {
        md << "    " << MakeSafeMermaidId("nd", static_cast<std::size_t>(si)) << " -->|\""
           << SanitizeMermaidLabel(l.protocol_id) << "\"| "
           << MakeSafeMermaidId("nd", static_cast<std::size_t>(ti)) << "\n";
      }
    }
    md << "  end\n";
  }
  md << "  subgraph sgPipe[\"6 境界遅延計測 (p50 / p99)\"]\n";
  md << "    t0[\"T0: 送信生成\"]\n";
  md << "    t1[\"T1: バス/UDP 受信\"]\n";
  md << "    t2[\"T2: HAL Ingress\"]\n";
  md << "    t3[\"T3: IPC Ready\"]\n";
  md << "    t4[\"T4: IPC 配送\"]\n";
  md << "    t5[\"T5: App CB\"]\n";
  for (std::size_t i = 0; i < 5; ++i) {
    const auto& seg = snap.segment_latency[i];
    md << "    t" << i << " -->|\"" << kSegments[i].short_label << "<br/>"
       << FormatLatencyUs(seg.p50_us) << " / " << FormatLatencyUs(seg.p99_us) << "\"| t" << (i + 1)
       << "\n";
  }
  md << "  end\n";
  md << "  classDef stage fill:#eff6ff,stroke:#2563eb,color:#0f172a\n";
  md << "  classDef hot fill:#fef3c7,stroke:#d97706,color:#0f172a\n";
  md << "  class t0,t1,t2,t3,t4,t5 stage\n";
  if (dom_share > 0.0) {
    md << "  class t" << (dom_idx + 1) << " hot\n";
  }
  md << "```\n\n";

  // 解説＋SVG チャート 1
  md << "## 区間別遅延内訳と分位点比較\n\n";
  md << "上段の 100% スタック棒グラフは `p50` と `p99` における各区間の寄与率、"
     << "下段は全体（`T5-T0`）および 5 区間の `p50`・`p90`・`p99`・`max` を比較したグラフです。"
     << "非ゼロ区間間の比率が 25 "
        "倍を超える場合は視認性維持のため自動で対数軸へ切り替わります。\n\n";
  md << "![区間別遅延内訳と分位点比較](" << breakdown_svg_rel << ")\n\n";

  // 解説＋SVG チャート 2
  md << "## 遅延分布ヒストグラムと CCDF テール曲線\n\n";
  md << "12 バケットの度数分布・累積割合（左）と、外れ値・テール遅延を捉えやすい対数縦軸の "
     << "CCDF 超過確率曲線（右）です。E2E の IQR は `" << FormatLatencyUs(snap.total_latency.iqr_us)
     << "`、RFC 3550 ジッタは `" << FormatLatencyUs(snap.total_latency.rfc3550_jitter_us)
     << "` です。\n\n";
  md << "![遅延分布ヒストグラムと CCDF テール曲線](" << ccdf_svg_rel << ")\n\n";

  // 詳細統計テーブル
  md << "## 詳細統計・品質・計測環境\n\n";
  md << "### 6 境界レイテンシ統計\n\n";
  md << "| 区間 | 件数 | min | p50 | p90 | p95 | p99 | p99.9 | p99.99 | max | mean | stddev | IQR "
        "| RFC3550 Jitter |\n";
  md << "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | "
        "---: | ---: |\n";
  auto write_stat_row = [&](const char* name, const LatencyStatsUs& s) {
    md << "| `" << name << "` | " << s.count << " | " << FormatLatencyUsPlain(s.min_us) << " | "
       << FormatLatencyUsPlain(s.p50_us) << " | " << FormatLatencyUsPlain(s.p90_us) << " | "
       << FormatLatencyUsPlain(s.p95_us) << " | " << FormatLatencyUsPlain(s.p99_us) << " | "
       << FormatLatencyUsPlain(s.p999_us) << " | " << FormatLatencyUsPlain(s.p9999_us) << " | "
       << FormatLatencyUsPlain(s.max_us) << " | " << FormatLatencyUsPlain(s.mean_us) << " | "
       << FormatLatencyUsPlain(s.stddev_us) << " | " << FormatLatencyUsPlain(s.iqr_us) << " | "
       << FormatLatencyUsPlain(s.rfc3550_jitter_us) << " |\n";
  };
  write_stat_row("T5-T0_total", snap.total_latency);
  for (std::size_t i = 0; i < 5; ++i) {
    write_stat_row(kSegments[i].key, snap.segment_latency[i]);
  }
  md << "\n";

  md << "### スループット・品質・リソース指標\n\n";
  md << "| 指標 | 実測値 |\n";
  md << "| :--- | :--- |\n";
  md << "| 有効サンプル数 / ドロップ数 / リング破棄 | " << snap.sample_count << " / "
     << snap.dropped_count << " / " << snap.ring_dropped_count << " |\n";
  md << "| ウォームアップ除外 / 非単調検出 | " << snap.warmup_skipped_count << " / "
     << snap.non_monotonic_count << " |\n";
  md << "| 計測時間 | " << FormatFixed(snap.duration_sec, 6) << " s |\n";
  md << "| スループット | " << FormatFixed(snap.messages_per_sec, 2) << " msg/s |\n";
  md << "| 有効ペイロード帯域 | " << FormatFixed(snap.effective_payload_mbps, 4) << " Mbps |\n";
  md << "| ヘッダオーバーヘッド比 | " << FormatFixed(snap.header_overhead_ratio * 100.0, 2)
     << "% |\n";
  md << "| ロス率（閾値） | " << FormatFixed(snap.loss_rate * 100.0, 2)
     << "%（<= " << FormatFixed(ctx.max_loss_rate_threshold * 100.0, 2) << "%） |\n";
  md << "| デッドライン超過件数 / 率 | " << snap.deadline_miss_count << " / "
     << FormatFixed(snap.deadline_miss_rate * 100.0, 2) << "% |\n";
  md << "| プロセス CPU 使用率 / Working Set | " << FormatFixed(snap.cpu_percent, 2) << "% / "
     << FormatBytes(snap.working_set_bytes) << " |\n\n";

  md << "### 計測環境・タイマー自己診断（`clock_diag`）\n\n";
  md << "| 項目 | 値 |\n";
  md << "| :--- | :--- |\n";
  md << "| OS プラットフォーム | `"
     << SanitizeMdCell(snap.clock_diag.platform_name.empty() ? "unknown"
                                                             : snap.clock_diag.platform_name)
     << "` |\n";
  md << "| クロック周波数 | " << FormatIntWithComma(snap.clock_diag.clock_frequency_hz)
     << " Hz |\n";
  md << "| 呼び出しコスト（median / p99） | " << snap.clock_diag.median_call_cost_ns << " ns / "
     << snap.clock_diag.p99_call_cost_ns << " ns |\n";
  md << "| 不確かさ Tick | " << snap.clock_diag.uncertainty_tick_ns << " ns |\n";
  md << "| TSC 由来推定 / 1 ms 周期 / スロットル解除 / 高分解能タイマー | "
     << (snap.clock_diag.likely_tsc_backed ? "yes" : "no") << " / "
     << (snap.clock_diag.timer_period_1ms_applied ? "yes" : "no") << " / "
     << (snap.clock_diag.power_throttling_disabled ? "yes" : "no") << " / "
     << (snap.clock_diag.high_res_waitable_timer_available ? "yes" : "no") << " |\n";
  md << "| 方式メモ | " << SanitizeMdCell(snap.clock_diag.note.empty() ? "-" : snap.clock_diag.note)
     << " |\n\n";

  md << "### 同梱アーティファクト\n\n";
  md << "| ファイル | 用途 |\n";
  md << "| :--- | :--- |\n";
  md << "| [`summary.json`](./summary.json) | 機械可読な集計 JSON（比較 CLI・外部連携用） |\n";
  md << "| [`metrics.csv`](./metrics.csv) | 全体＋5 区間の統計 CSV |\n";
  md << "| [`trace.pftrace`](./trace.pftrace) | Perfetto UI 相関トレース |\n";
  md << "| [`capture.pcapng`](./capture.pcapng) | Wireshark パケットキャプチャ |\n";
  md << "| [`latency_breakdown.svg`](" << breakdown_svg_rel
     << ") | 区間別寄与率・分位点比較グラフ（SVG） |\n";
  md << "| [`latency_ccdf.svg`](" << ccdf_svg_rel
     << ") | ヒストグラム・CCDF テール曲線グラフ（SVG） |\n\n";

  md << "※ Wireshark や Perfetto UI のスクリーンショットを `.png` や `.jxl`（JPEG "
        "XL）で同フォルダへ保存し、標準 Markdown の画像リンクで追記すると Lucivo "
        "でそのまま統合閲覧できます。\n";

  return md.str();
}

bool WriteSummaryReportFiles(const MetricsSnapshot& snap, const std::string& output_dir,
                             const SummaryReportContext& ctx) {
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::create_directories(output_dir, ec);
  if (ec) {
    return false;
  }
  const std::string breakdown_svg = RenderLatencyBreakdownSvg(snap, ctx);
  const std::string ccdf_svg = RenderLatencyCcdfSvg(snap, ctx);
  const std::string summary_md =
      RenderSummaryMarkdown(snap, ctx, "./latency_breakdown.svg", "./latency_ccdf.svg");

  const bool ok_b =
      WriteTextFile((fs::path(output_dir) / "latency_breakdown.svg").string(), breakdown_svg);
  const bool ok_c = WriteTextFile((fs::path(output_dir) / "latency_ccdf.svg").string(), ccdf_svg);
  const bool ok_m = WriteTextFile((fs::path(output_dir) / "summary.md").string(), summary_md);
  return ok_b && ok_c && ok_m;
}

}  // namespace anl::profiling
