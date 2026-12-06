import copy
import json
import unittest

from verify import BASE, verify_passes


class PassManifestTests(unittest.TestCase):
    def test_valid_examples(self):
        for manifest in sorted(BASE.rglob("linkspan-v2.json")):
            with self.subTest(pack=manifest.parent.parent.name):
                verify_passes(manifest, json.loads(manifest.read_text(encoding="utf-8")))

    def test_bloom_requires_file_even_with_shader(self):
        manifest = BASE / "KokiriBloom/shaders/linkspan-v2.json"
        valid = json.loads(manifest.read_text(encoding="utf-8"))
        for legacy_alias in (False, True):
            with self.subTest(shader=legacy_alias):
                invalid = copy.deepcopy(valid)
                first_pass = invalid["passes"][0]
                file = first_pass.pop("file")
                if legacy_alias:
                    first_pass["shader"] = file
                with self.assertRaisesRegex(ValueError, "campo obrigatório file"):
                    verify_passes(manifest, invalid)

    def test_bloom_requires_name_and_inputs(self):
        manifest = BASE / "KokiriBloom/shaders/linkspan-v2.json"
        valid = json.loads(manifest.read_text(encoding="utf-8"))
        for field in ("name", "inputs"):
            with self.subTest(field=field):
                invalid = copy.deepcopy(valid)
                del invalid["passes"][0][field]
                with self.assertRaisesRegex(ValueError, "campo obrigatório " + field):
                    verify_passes(manifest, invalid)


if __name__ == "__main__":
    unittest.main(verbosity=2)
