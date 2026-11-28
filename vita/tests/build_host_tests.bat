@echo off
rem Builds and runs the platform-independent core tests on Windows with MSVC.
rem /fp:strict keeps float math IEEE-exact (no contraction), matching the JVM.
setlocal

set "VCVARS=%VCVARS64%"
if "%VCVARS%"=="" set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
  echo vcvars64.bat not found. Set VCVARS64 to its path.
  exit /b 2
)
call "%VCVARS%" >nul 2>&1 || exit /b 2

rem Paths are relative to the vita folder: absolute ones made the cl command longer than cmd.exe's
rem 8191-character limit. No trailing backslash: a "\" before a closing quote escapes it for cl.
pushd "%~dp0.."
set "HERE=tests"
set "SRC=src"
set "OUT=build-host"
if not exist "%OUT%" mkdir "%OUT%"

cl /nologo /std:c++17 /EHsc /W4 /permissive- /O2 /fp:strict /utf-8 /D_CRT_SECURE_NO_WARNINGS ^
  /I "%SRC%" /I "%HERE%" /I "%HERE%\..\include" /I "%HERE%\..\third_party" ^
  "%HERE%\main.cpp" "%HERE%\BeatmapParserTest.cpp" "%HERE%\SliderPathTest.cpp" "%HERE%\ControlPointsAndHitObjectsTest.cpp" ^
  "%HERE%\DifficultyCalculatorTest.cpp" "%HERE%\PerformanceCalculatorTest.cpp" "%HERE%\ModTest.cpp" ^
  "%HERE%\ModSettingsTest.cpp" "%HERE%\ScoringReplayTest.cpp" "%HERE%\ClockTest.cpp" "%HERE%\AudioTest.cpp" ^
  "%HERE%\SkinTest.cpp" "%HERE%\SliderGeometryTest.cpp" "%HERE%\ImageTest.cpp" "%HERE%\RenderTest.cpp" "%HERE%\GameplayTest.cpp" "%HERE%\GameplayRenderTest.cpp" "%HERE%\LibraryTest.cpp" "%HERE%\UiTest.cpp" "%HERE%\NetTest.cpp" "%HERE%\ProfileTest.cpp" "%HERE%\TouchTest.cpp" ^
  "%SRC%\math\PathApproximation.cpp" "%SRC%\beatmaps\SliderPath.cpp" "%SRC%\beatmaps\HitObject.cpp" ^
  "%SRC%\beatmaps\Beatmap.cpp" "%SRC%\beatmaps\BeatmapProcessor.cpp" "%SRC%\beatmaps\BeatmapParser.cpp" ^
  "%SRC%\utils\Md5.cpp" "%SRC%\mods\ModSet.cpp" "%SRC%\mods\ModEffects.cpp" "%SRC%\mods\ModRandom.cpp" "%SRC%\mods\ModSettings.cpp" ^
  "%SRC%\math\JavaNumbers.cpp" "%SRC%\utils\Json.cpp" "%SRC%\utils\Zip.cpp" "%SRC%\utils\JavaSerialization.cpp" ^
  "%SRC%\scoring\StatisticV2.cpp" "%SRC%\replay\Replay.cpp" ^
  "%SRC%\timing\Clocks.cpp" "%SRC%\game\GameplayClocks.cpp" ^
  "%SRC%\audio\WavDecoder.cpp" "%SRC%\audio\Decoders.cpp" "%SRC%\audio\Dsp.cpp" "%SRC%\audio\MusicStream.cpp" ^
  "%SRC%\audio\Mixer.cpp" ^
  "%SRC%\skin\SkinIni.cpp" "%SRC%\skin\Skin.cpp" "%SRC%\skin\SkinTextures.cpp" "%SRC%\skin\SkinTextureCache.cpp" ^
  "%SRC%\gfx\SliderGeometry.cpp" "%SRC%\gfx\Image.cpp" "%SRC%\gfx\JpegDecoder.cpp" ^
  "%SRC%\gfx\DrawList.cpp" "%SRC%\gfx\TextureAtlas.cpp" "%SRC%\gfx\TextureText.cpp" "%SRC%\gfx\SoftwareRenderer.cpp" ^
  "%SRC%\input\InputMapper.cpp" "%SRC%\game\OffsetCalibration.cpp" ^
  "%SRC%\game\Cursor.cpp" "%SRC%\game\GameplaySession.cpp" "%SRC%\game\GameplayRenderer.cpp" "%SRC%\game\GameplayAudio.cpp" "%SRC%\game\HudLeaderboard.cpp" "%SRC%\content\ZipArchive.cpp" "%SRC%\content\BeatmapImporter.cpp" "%SRC%\data\BeatmapLibrary.cpp" "%SRC%\data\ScoreDatabase.cpp" "%SRC%\gfx\BitmapFont.cpp" "%SRC%\ui\UiResources.cpp" "%SRC%\ui\SongSelectScene.cpp" "%SRC%\ui\ResultsScene.cpp" "%SRC%\ui\PauseMenu.cpp" "%SRC%\ui\ModMenuScene.cpp" "%SRC%\ui\MainMenuScene.cpp" "%SRC%\ui\SettingsScene.cpp" "%SRC%\data\Settings.cpp" "%SRC%\data\BeatmapProperties.cpp" "%SRC%\ui\BeatmapListingScene.cpp" "%SRC%\net\Http.cpp" "%SRC%\net\BeatmapMirror.cpp" "%SRC%\data\Profiles.cpp" "%SRC%\net\FtpUtil.cpp" "%SRC%\ui\ProfileScene.cpp" "%SRC%\ui\ProfilePanel.cpp" "%SRC%\ui\ButtonHints.cpp" "%SRC%\game\TouchRouter.cpp" "%SRC%\ui\I18n.cpp" ^
  "%SRC%\platform\FileSystemUtil.cpp" "%SRC%\platform\host\HostFileSystem.cpp" ^
  "%SRC%\difficulty\DifficultyHitObject.cpp" "%SRC%\difficulty\Evaluators.cpp" "%SRC%\difficulty\Skills.cpp" ^
  "%SRC%\difficulty\DifficultyCalculator.cpp" "%SRC%\difficulty\PerformanceCalculator.cpp" ^
  /Fo"%OUT%/" /Fe"%OUT%/odv_core_tests.exe" || exit /b 1

"%OUT%\odv_core_tests.exe" "%HERE%\..\..\tests\test\resources"
