import unittest

import release_assets

DIGEST_A = "a" * 64
DIGEST_B = "0123456789abcdef" * 4


class AssetNamesTest(unittest.TestCase):
    def test_lists_the_five_archives_of_a_release(self):
        names = release_assets.asset_names("1.2.3")

        self.assertEqual(
            names,
            [
                "brace-1.2.3-Linux-x86_64.tar.gz",
                "brace-1.2.3-Linux-x86_64.zip",
                "brace-1.2.3-Darwin-arm64.tar.gz",
                "brace-1.2.3-Darwin-arm64.zip",
                "brace-1.2.3-Windows-AMD64.zip",
            ],
        )

    def test_download_url_puts_a_v_before_the_tag_only(self):
        url = release_assets.download_url("1.2.3", "brace-1.2.3-Windows-AMD64.zip")

        self.assertEqual(
            url,
            "https://github.com/KrzysztofDomanski/brace/releases/download/v1.2.3/"
            "brace-1.2.3-Windows-AMD64.zip",
        )


class VersionTest(unittest.TestCase):
    def test_accepts_three_numbers(self):
        self.assertTrue(release_assets.is_version("0.10.2"))

    def test_rejects_other_shapes(self):
        for text in ("v1.2.3", "1.2", "1.2.3.4", "1.2.3-rc1", "1.2.3\n", "", "1..3"):
            with self.subTest(text=text):
                self.assertFalse(release_assets.is_version(text))


class ParseSumsTest(unittest.TestCase):
    def test_maps_each_file_name_to_its_digest(self):
        text = f"{DIGEST_A}  brace-1.2.3-Linux-x86_64.tar.gz\n{DIGEST_B}  brace-1.2.3-Windows-AMD64.zip\n"

        digests = release_assets.parse_sums(text)

        self.assertEqual(
            digests,
            {
                "brace-1.2.3-Linux-x86_64.tar.gz": DIGEST_A,
                "brace-1.2.3-Windows-AMD64.zip": DIGEST_B,
            },
        )

    def test_rejects_a_line_in_another_format(self):
        bad_lines = (
            f"{DIGEST_A} *brace.zip",
            f"{DIGEST_A.upper()}  brace.zip",
            f"{DIGEST_A}  ../brace.zip",
            f"{DIGEST_A[:-1]}  brace.zip",
            "not a sums line",
        )
        for line in bad_lines:
            with self.subTest(line=line):
                with self.assertRaisesRegex(release_assets.SumsError, "line 1 of SHA256SUMS"):
                    release_assets.parse_sums(line + "\n")

    def test_rejects_a_file_listed_twice(self):
        text = f"{DIGEST_A}  brace.zip\n{DIGEST_B}  brace.zip\n"

        with self.assertRaisesRegex(release_assets.SumsError, "lists brace.zip twice"):
            release_assets.parse_sums(text)


if __name__ == "__main__":
    unittest.main()
