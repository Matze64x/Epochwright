#include <catch2/catch_test_macros.hpp>

#include <string>

#include "update/manifest.hpp"

namespace
{
// a pair of keys made for these tests; its private part was thrown away
const std::string public_key = "0fdb69128655011b805e13c0c273ee80375f0f1f894743a88012fea346aab045e814e5ada7e4156d1f025c8ae1f906b33e9a5e647fe0429e3de69f2e5c48f447";

std::string make_content(const std::string& product, const std::string& file)
{
	return "product=" + product + "\nversion=1.2.3\nreplay_version=7\nfile=" + file + "\nsize=1000\nsha256=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n";
}

std::string sign(const std::string& signature, const std::string& content)
{
	return "signature=" + signature + "\n" + content;
}

const std::string signature = "0b29aa630a7efbb2df345e6d23cb57569247c81eb267c5981cc752d20c341f04bff752a1527a62ae941560ae08ce0420ff63c73dc7979da8da90ad4e5aca513a";
} // namespace

TEST_CASE("versions are compared by their numbers")
{
	CHECK(update::parse_version("0.10.0") > update::parse_version("0.9.12"));
	CHECK(update::parse_version("1.2.3") == update::Version{{1, 2, 3}});
	CHECK(update::to_string(*update::parse_version("1.2.3")) == "1.2.3");
	for (const char* const text : {"", "1", "1.2", "1.2.3.4", "1.2.", "1.2.x", "v1.2.3", "1.-2.3", "1.2.3 ", "1.2.99999999999"}) CHECK_FALSE(update::parse_version(text));
}

#ifdef _WIN32
TEST_CASE("a signed manifest is read")
{
	const update::Manifest manifest = update::parse_manifest(sign(signature, make_content("game", "game-1.2.3.exe")), "game", public_key);
	CHECK(manifest.version == update::Version{{1, 2, 3}});
	CHECK(manifest.replay_version == 7);
	CHECK(manifest.file_name == "game-1.2.3.exe");
	CHECK(manifest.byte_size == 1000);
	CHECK(manifest.sha256.starts_with("0123456789abcdef"));
}

TEST_CASE("a manifest that was changed is rejected")
{
	std::string text = sign(signature, make_content("game", "game-1.2.3.exe"));
	text.replace(text.find("1.2.3"), 5, "1.2.4");
	CHECK_THROWS_AS(update::parse_manifest(text, "game", public_key), update::UpdateError);
	CHECK_THROWS_AS(update::parse_manifest(sign(signature, make_content("game", "game-1.2.3.exe")) + "size=5\n", "game", public_key), update::UpdateError);
}
#endif

TEST_CASE("a manifest without a valid signature is rejected")
{
	const std::string content = make_content("game", "game-1.2.3.exe");
	std::string other_key = public_key;
	other_key.back() = '0';
	CHECK_THROWS_AS(update::parse_manifest(content, "game", public_key), update::UpdateError);
	CHECK_THROWS_AS(update::parse_manifest("", "game", public_key), update::UpdateError);
	CHECK_THROWS_AS(update::parse_manifest(sign("", content), "game", public_key), update::UpdateError);
	CHECK_THROWS_AS(update::parse_manifest(sign(std::string(128, '0'), content), "game", public_key), update::UpdateError);
	CHECK_THROWS_AS(update::parse_manifest(sign(signature, content), "game", other_key), update::UpdateError);
	CHECK_THROWS_AS(update::parse_manifest(sign(signature, content), "game", ""), update::UpdateError);
}

TEST_CASE("signed manifests of other programs or with paths are rejected")
{
	CHECK_THROWS_AS(update::parse_manifest(sign("464967cfa83b50e4dd3ac1128ef9344a19176dfa17639cb9391e6587349d0a91d9db12233b7b5fa664ab3b95ff618eeb8ea62bac0097748c050c8f153797aa15", make_content("other", "game-1.2.3.exe")), "game", public_key), update::UpdateError);
	CHECK_THROWS_AS(update::parse_manifest(sign("ad1dd96bce1907095a602c52aeef03213ee034b0fe392bef7671ad30e555a9dacd34427ffb80210365fb39d46820ad145799e982980c16860a2b0c230601700b", make_content("game", "../game.exe")), "game", public_key), update::UpdateError);
}
