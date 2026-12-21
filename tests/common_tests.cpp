#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "common/diagnostic_renderer.hpp"
#include "common/source.hpp"

#include <sstream>

using namespace vela;
using namespace vela_test;

TEST_CASE(source_line_and_column_mapping) {
    SourceManager sources;
    const FileId file = sources.add("demo.vela", "one\ntwo\nthree");
    const SourceFile& source = sources.get(file);

    CHECK_EQ(source.line_count(), 3U);
    CHECK_EQ(source.line_text(1), std::string_view("one"));
    CHECK_EQ(source.line_text(2), std::string_view("two"));
    CHECK_EQ(source.line_text(3), std::string_view("three"));
    CHECK(source.line_text(4).empty());
    CHECK(source.line_text(0).empty());

    const LineCol first = source.line_col(0);
    CHECK_EQ(first.line, 1U);
    CHECK_EQ(first.column, 1U);

    const LineCol second = source.line_col(4); // 't' of "two"
    CHECK_EQ(second.line, 2U);
    CHECK_EQ(second.column, 1U);

    const LineCol third = source.line_col(8); // 't' of "three"
    CHECK_EQ(third.line, 3U);
    CHECK_EQ(third.column, 1U);

    const LineCol end = source.line_col(static_cast<std::uint32_t>(source.text.size()));
    CHECK_EQ(end.line, 3U);
    CHECK_EQ(end.column, 6U);

    CHECK_EQ(source.line_start(2), 4U);
    CHECK_EQ(merge_spans(Span::make(file, 0, 2), Span::make(file, 4, 7)).begin, 0U);
    CHECK_EQ(merge_spans(Span::make(file, 0, 2), Span::make(file, 4, 7)).end, 7U);
}

TEST_CASE(source_normalises_newlines_and_bom) {
    SourceManager sources;
    const FileId file = sources.add("crlf.vela", "\xEF\xBB\xBF" "a\r\nb\rc\n");
    const SourceFile& source = sources.get(file);

    CHECK_EQ(source.text, std::string("a\nb\nc\n"));
    CHECK_EQ(source.line_count(), 4U);
    CHECK_EQ(source.line_text(1), std::string_view("a"));
    CHECK_EQ(source.line_text(2), std::string_view("b"));
    CHECK_EQ(source.line_text(3), std::string_view("c"));
    CHECK(source.line_text(4).empty());

    const LineCol line3 = source.line_col(4);
    CHECK_EQ(line3.line, 3U);
    CHECK_EQ(line3.column, 1U);
}

TEST_CASE(diagnostic_bag_counts_errors) {
    DiagnosticBag bag;
    CHECK(bag.empty());
    CHECK(!bag.has_errors());

    bag.warning("W001", Span{}, "careful");
    CHECK(!bag.empty());
    CHECK(!bag.has_errors());
    CHECK_EQ(bag.error_count(), 0U);

    bag.error("T001", Span{}, "nope");
    bag.error("T002", Span{}, "also nope");
    CHECK(bag.has_errors());
    CHECK_EQ(bag.error_count(), 2U);
    CHECK_EQ(bag.all().size(), 3U);

    DiagnosticBag other;
    other.error("T003", Span{}, "third");
    bag.extend(std::move(other));
    CHECK_EQ(bag.all().size(), 4U);
    CHECK(other.empty());

    bag.clear();
    CHECK(bag.empty());
}

TEST_CASE(render_diagnostic_text_with_caret) {
    SourceManager sources;
    const FileId file = sources.add("bad.vela", "fun main() {\n    val x: Int = \"hi\"\n}\n");
    const std::string& text = sources.get(file).text;
    const auto begin = static_cast<std::uint32_t>(text.find("\"hi\""));
    const auto end = begin + 4;

    Diagnostic diagnostic;
    diagnostic.code = "T001";
    diagnostic.severity = Severity::Error;
    diagnostic.message = "type mismatch: expected Int, found String";
    diagnostic.span = Span::make(file, begin, end);
    diagnostic.notes.push_back("this is a note");

    std::ostringstream out;
    render_diagnostic_text(out, sources, diagnostic);
    const std::string rendered = out.str();

    CHECK(rendered.find("error[T001]: type mismatch: expected Int, found String") != std::string::npos);
    CHECK(rendered.find("--> bad.vela:2:18") != std::string::npos);
    CHECK(rendered.find("2 |     val x: Int = \"hi\"") != std::string::npos);
    CHECK(rendered.find("^^^^") != std::string::npos);
    CHECK(rendered.find("= note: this is a note") != std::string::npos);
}

TEST_CASE(render_diagnostic_without_span) {
    SourceManager sources;
    Diagnostic diagnostic;
    diagnostic.code = "T010";
    diagnostic.severity = Severity::Error;
    diagnostic.message = "program must define 'fun main()'";

    std::ostringstream out;
    render_diagnostic_text(out, sources, diagnostic);
    const std::string rendered = out.str();
    CHECK(rendered.find("error[T010]: program must define 'fun main()'") != std::string::npos);
    CHECK(rendered.find("-->") == std::string::npos);
}

TEST_CASE(json_escaping_and_report) {
    CHECK_EQ(json_escape("plain"), std::string("plain"));
    CHECK_EQ(json_escape("a\"b\\c\nd\te"), std::string("a\\\"b\\\\c\\nd\\te"));
    CHECK_EQ(json_escape(std::string("x\x01y")), std::string("x\\u0001y"));

    SourceManager sources;
    const FileId file = sources.add("quote.vela", "val x = 1\n");
    Diagnostic diagnostic;
    diagnostic.code = "T001";
    diagnostic.severity = Severity::Error;
    diagnostic.message = "bad \"thing\" here";
    diagnostic.span = Span::make(file, 0, 3);
    diagnostic.notes.push_back("note with \"quotes\"");

    const std::string report = json_report(sources, {diagnostic});
    CHECK(report.find("\"ok\":false") != std::string::npos);
    CHECK(report.find("\"code\":\"T001\"") != std::string::npos);
    CHECK(report.find("\"severity\":\"error\"") != std::string::npos);
    CHECK(report.find("\"message\":\"bad \\\"thing\\\" here\"") != std::string::npos);
    CHECK(report.find("\"file\":\"quote.vela\"") != std::string::npos);
    CHECK(report.find("\"line\":1") != std::string::npos);
    CHECK(report.find("\"column\":1") != std::string::npos);
    CHECK(report.find("\"endLine\":1") != std::string::npos);
    CHECK(report.find("\"endColumn\":4") != std::string::npos);
    CHECK(report.find("\"offset\":0") != std::string::npos);
    CHECK(report.find("\"length\":3") != std::string::npos);
    CHECK(report.find("\"notes\":[\"note with \\\"quotes\\\"\"]") != std::string::npos);

    const std::string empty = json_report(sources, {});
    CHECK(empty.find("\"ok\":true") != std::string::npos);
    CHECK(empty.find("\"diagnostics\":[]") != std::string::npos);
}

TEST_CASE(json_report_with_null_location) {
    SourceManager sources;
    Diagnostic diagnostic;
    diagnostic.code = "T010";
    diagnostic.severity = Severity::Error;
    diagnostic.message = "no main";
    const std::string report = json_report(sources, {diagnostic});
    CHECK(report.find("\"file\":null") != std::string::npos);
    CHECK(report.find("\"line\":null") != std::string::npos);
    CHECK(report.find("\"ok\":false") != std::string::npos);
}
