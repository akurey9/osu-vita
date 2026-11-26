"""Builds the .osz import fixture with Python's zipfile (an independent ZIP writer)."""
import zipfile, sys, os

here = os.path.dirname(os.path.abspath(__file__))

def osu(version, ar, bpm_ms):
    return (
        "osu file format v14\n\n[General]\nAudioFilename: audio.mp3\nPreviewTime: 1234\nMode: 0\n\n"
        "[Metadata]\nTitle:Test Title\nTitleUnicode:Test Title\nArtist:Test Artist\nArtistUnicode:Test Artist\n"
        "Creator:Someone\nVersion:%s\nSource:\nTags:fixture\nBeatmapID:42\nBeatmapSetID:123\n\n"
        "[Difficulty]\nHPDrainRate:5\nCircleSize:4\nOverallDifficulty:7\nApproachRate:%s\nSliderMultiplier:1.4\nSliderTickRate:1\n\n"
        "[Events]\n0,0,\"sub/bg.jpg\",0,0\n\n"
        "[TimingPoints]\n0,%s,4,2,0,100,1,0\n20000,250,4,2,0,100,1,0\n\n"
        "[HitObjects]\n100,100,1000,1,0,0:0:0:0:\n400,100,2000,1,0,0:0:0:0:\n200,300,3000,2,0,L|400:300,1,140\n"
        "256,192,5000,12,0,7000,0:0:0:0:\n300,300,21000,1,0,0:0:0:0:\n" % (version, ar, bpm_ms)
    )

path = os.path.join(here, "123 Test Artist - Test Title [no video].osz")
with zipfile.ZipFile(path, "w") as z:
    z.writestr(zipfile.ZipInfo("Test Artist - Test Title (Someone) [Easy].osu"), osu("Easy", 5, 500), compress_type=zipfile.ZIP_DEFLATED)
    z.writestr(zipfile.ZipInfo("Test Artist - Test Title (Someone) [Hard].osu"), osu("Hard", 9, 500), compress_type=zipfile.ZIP_DEFLATED)
    z.writestr(zipfile.ZipInfo("audio.mp3"), bytes(range(256)) * 8, compress_type=zipfile.ZIP_STORED)
    z.writestr(zipfile.ZipInfo("sub/"), b"")
    z.writestr(zipfile.ZipInfo("sub/bg.jpg"), b"\xff\xd8\xff" + b"x" * 100, compress_type=zipfile.ZIP_DEFLATED)
    z.writestr(zipfile.ZipInfo("../evil.txt"), b"escape", compress_type=zipfile.ZIP_DEFLATED)
print(path)
