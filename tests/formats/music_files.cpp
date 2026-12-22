#include "music_files.hpp"

#include <bit>
#include <string>

#include "byte_writer.hpp"

namespace
{
using Bytes = std::vector<std::byte>;

void append_id(Bytes& data, std::string_view id)
{
	for (const char c : id) append_u8(data, std::size_t(c));
}

Bytes make_words(std::initializer_list<std::size_t> values)
{
	Bytes data;
	for (const std::size_t value : values) append_u32(data, value);
	return data;
}

Bytes make_wide(std::string_view text)
{
	Bytes data;
	for (const char c : text) append_u16(data, std::size_t(c));
	append_u16(data, 0);
	return data;
}

// four quarters with two grids each
void append_meter(Bytes& data)
{
	append_u8(data, 4);
	append_u8(data, 4);
	append_u16(data, 2);
}

void append_double(Bytes& data, double value)
{
	const uint64_t bits = std::bit_cast<uint64_t>(value);
	append_u32(data, bits & 0xffffffff);
	append_u32(data, bits >> 32);
}

Bytes make_reference(std::string_view file)
{
	return make_list("LIST", "DMRF", {make_chunk("file", make_wide(file))});
}
} // namespace

Bytes make_chunk(std::string_view id, const Bytes& content)
{
	Bytes data;
	append_id(data, id);
	append_u32(data, content.size());
	append(data, content);
	if (content.size() % 2 == 1) append_u8(data, 0);
	return data;
}

Bytes make_list(std::string_view kind, std::string_view id, const std::vector<Bytes>& chunks)
{
	Bytes content;
	append_id(content, id);
	for (const Bytes& chunk : chunks) append(content, chunk);
	return make_chunk(kind, content);
}

Bytes make_dls(std::size_t sample_count, uint32_t loop_start, uint32_t loop_length)
{
	Bytes settings = make_words({20});
	append_u16(settings, 69);
	append_u16(settings, 0);
	append_u32(settings, std::size_t(uint32_t(-6 * 655360)));
	append(settings, make_words({0, 1, 16, 0, loop_start, loop_length}));
	Bytes ranges;
	for (const std::size_t value : {10, 100, 0, 127, 0, 0}) append_u16(ranges, value);
	const Bytes region = make_list("LIST", "rgn ", {make_chunk("rgnh", ranges), make_chunk("wsmp", settings), make_chunk("wlnk", make_words({0, 1, 0}))});
	// ends after a tenth of a second
	Bytes connections = make_words({8, 1});
	for (const std::size_t value : {0, 0, 0x209, 0}) append_u16(connections, value);
	append_u32(connections, std::size_t(uint32_t(-3986 * 65536)));
	const Bytes instrument = make_list("LIST", "ins ", {make_chunk("insh", make_words({1, 0x0102, 3})), make_list("LIST", "lrgn", {region}), make_list("LIST", "lart", {make_chunk("art1", connections)})});

	Bytes format;
	append_u16(format, 1);
	append_u16(format, 1);
	append_u32(format, 28160);
	append_u32(format, 56320);
	append_u16(format, 2);
	append_u16(format, 16);
	Bytes samples;
	for (std::size_t i = 0; i < sample_count; i++) append_u16(samples, i % 8 < 4 ? 30000 : 65536 - 30000);
	const Bytes wave = make_list("LIST", "wave", {make_chunk("fmt ", format), make_chunk("data", samples)});
	return make_list("RIFF", "DLS ", {make_list("LIST", "lins", {instrument}), make_chunk("ptbl", make_words({8, 1, 0})), make_list("LIST", "wvpl", {wave})});
}

Bytes make_segment()
{
	Bytes tempo = make_words({16, 0, 0});
	append_double(tempo, 120.0);
	Bytes chord = make_words({40});
	append(chord, Bytes(40));
	append(chord, make_words({1, 18, 0x891, 0xab5ab5, 0, 1}));
	append_u16(chord, 0);
	Bytes instrument = make_words({0x010203, 0, 0, 0, 0, 0, 5, 0xe3});
	append_u8(instrument, 64);
	append_u8(instrument, 127);
	append_u16(instrument, 65536 - 12);
	append_u32(instrument, 0);
	const Bytes band = make_list("RIFF", "DMBD", {make_list("LIST", "lbil", {make_list("LIST", "lbin", {make_chunk("bins", instrument), make_reference("Test.dls")})})});
	const std::vector<Bytes> tracks{make_chunk("tetr", tempo), make_list("LIST", "cord", {make_chunk("crdh", make_words({0})), make_chunk("crdb", chord)}), make_reference("Test.sty"), band};
	return make_list("RIFF", "DMSG", {make_chunk("segh", make_words({0, 4 * 3072, 0, 0, 0, 0})), make_list("LIST", "trkl", tracks)});
}

Bytes make_style()
{
	Bytes header;
	append_meter(header);
	append_double(header, 120.0);

	Bytes part_header;
	append_meter(part_header);
	append(part_header, Bytes(32 * 4));
	append(part_header, Bytes(16, std::byte(7)));
	append_u16(part_header, 1);
	append_u8(part_header, 14);
	append(part_header, Bytes(3));
	Bytes notes = make_words({22, 2, 0xffffffff, 700});
	append_u16(notes, 65536 - 10);
	append_u16(notes, 0x6300);
	append_u8(notes, 127);
	append(notes, Bytes(4));
	append_u8(notes, 16);
	Bytes curves = make_words({28, 0, 0xffffffff, 768, 0});
	for (const std::size_t value : {0, 100, 127, 0}) append_u16(curves, value);
	for (const std::size_t value : {4, 0, 7, 0}) append_u8(curves, value);
	std::vector<Bytes> chunks{make_chunk("styh", header), make_list("LIST", "part", {make_chunk("prth", part_header), make_chunk("note", notes), make_chunk("crve", curves)})};

	struct Pattern
	{
		std::string_view name;
		std::size_t groove;
		std::size_t embellishment;
	};
	for (const Pattern& pattern : {Pattern{"Intro", 1, 4}, Pattern{"Calm", 2, 0}, Pattern{"Tense", 3, 0}, Pattern{"Battle", 4, 0}, Pattern{"End", 2, 8}})
	{
		Bytes pattern_header;
		append_meter(pattern_header);
		append_u8(pattern_header, pattern.groove);
		append_u8(pattern_header, pattern.groove);
		append_u16(pattern_header, pattern.embellishment);
		append_u16(pattern_header, 1);
		Bytes reference(16, std::byte(7));
		append_u16(reference, 5);
		append(reference, Bytes(4));
		chunks.push_back(make_list("LIST", "pttn", {make_chunk("ptnh", pattern_header), make_list("LIST", "UNFO", {make_chunk("UNAM", make_wide(pattern.name))}), make_list("LIST", "pref", {make_chunk("prfc", reference)})}));
	}
	return make_list("RIFF", "DMST", chunks);
}
