#include <catch2/catch_all.hpp>
import std;
import codeclipper;

using namespace codeclipper;

TEST_CASE("Glob Matcher Features", "[glob]") {
    SECTION("Wildcards '*' and '?' respect directory slashes") {
        CHECK(globMatch("main.cxx", "*.cxx"));
        CHECK_FALSE(globMatch("src/main.cxx", "*.cxx"));
        CHECK(globMatch("src/main.cxx", "*/*.cxx"));

        CHECK(globMatch("a1b", "a?b"));
        CHECK_FALSE(globMatch("a/b", "a?b"));
    }

    SECTION("Globstar '**' matches zero or more directories") {
        CHECK(globMatch("main.cxx", "**/*.cxx"));
        CHECK(globMatch("src/main.cxx", "**/*.cxx"));
        CHECK(globMatch("src/core/detail/main.cxx", "**/*.cxx"));

        CHECK(globMatch("src/main.cxx", "src/**/main.cxx"));
        CHECK(globMatch("src/a/b/main.cxx", "src/**/main.cxx"));
        CHECK(globMatch("src/a/b/c.txt", "src/**"));
    }

    SECTION("Character classes and ranges '[...]'") {
        CHECK(globMatch("file1.txt", "file[0-9].txt"));
        CHECK_FALSE(globMatch("fileA.txt", "file[0-9].txt"));

        CHECK(globMatch("fileA.txt", "file[!0-9].txt"));
        CHECK(globMatch("fileA.txt", "file[^0-9].txt"));
        CHECK_FALSE(globMatch("file/.txt", "file[!0-9].txt"));

        CHECK(globMatch("test_b.cxx", "test_[abc].cxx"));
    }

    SECTION("Escaped special characters") {
        CHECK(globMatch("a*b.txt", "a\\*b.txt"));
        CHECK_FALSE(globMatch("axb.txt", "a\\*b.txt"));
        CHECK(globMatch("file[1].txt", "file\\[1\\].txt"));
    }

    SECTION("Brace expansion '{a,b}'") {
        auto expanded = expandBraces("src/*.{cxx,hxx}");
        REQUIRE(expanded.size() == 2);
        CHECK(expanded[0] == "src/*.cxx");
        CHECK(expanded[1] == "src/*.hxx");

        auto nested = expandBraces("{src,include}/**/*.{c,h{,pp}}");
        REQUIRE(nested.size() == 6);
        CHECK(std::ranges::contains(nested, "include/**/*.hpp"));
    }
}

TEST_CASE("PathFilter Logic", "[filter]") {
    RuntimeConfig config;

    SECTION("Manual Ignore patterns with slash") {
        config.ignorePatterns = {"temp/"};
        PathFilter filter(config);

        CHECK(filter.isIgnored("temp", true));
        CHECK(filter.isIgnored("temp/data.txt", false));
        CHECK_FALSE(filter.isIgnored("temp", false));
        CHECK_FALSE(filter.isIgnored("src/main.cpp", false));
    }

    SECTION("Default Hidden Rules and .gitignore") {
        PathFilter filter(config);

        CHECK(filter.isIgnored(".git", true));
        CHECK(filter.isIgnored(".git/config", false));

        CHECK_FALSE(filter.isIgnored(".gitignore", false));
        CHECK(filter.isIgnored(".idea", true));
    }

    SECTION("Only patterns filtering") {
        config.onlyPatterns = {"src/*", "include/"};
        PathFilter filter(config);

        CHECK_FALSE(filter.isIgnored("src", true));
        CHECK_FALSE(filter.isIgnored("src/app.cpp", false));
        CHECK_FALSE(filter.isIgnored("include", true));
        CHECK_FALSE(filter.isIgnored("include/header.h", false));

        CHECK(filter.isIgnored("tests", true));
        CHECK(filter.isIgnored("tests/test.cpp", false));
    }

    SECTION("Unanchored and brace-expanded '--only' patterns allow subdirectory traversal") {
        config.onlyPatterns = {"*.{cxx,hxx}"};
        PathFilter filter(config);

        CHECK_FALSE(filter.isIgnored("src", true));
        CHECK_FALSE(filter.isIgnored("src/core", true));
        CHECK_FALSE(filter.isIgnored("src/core/engine.cxx", false));
        CHECK_FALSE(filter.isIgnored("include/engine.hxx", false));
        CHECK(filter.isIgnored("README.md", false));
    }
}