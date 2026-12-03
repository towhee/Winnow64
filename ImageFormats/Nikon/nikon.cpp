#include "nikon.h"
#include "Metadata/colorspaces.h"
#include "Metadata/xmpapply.h"
#include "Metadata/previewturn.h"
#include "Main/global.h"
#include "Metadata/iptc.h"      // req'd to report embedded jpeg
#include "ImageFormats/Raw/tiffwalk.h"
#include "ImageFormats/Raw/rawimage.h"
#include "ImageFormats/Raw/cameramatrix.h"

// ExifTool documentation: https://exiftool.org/TagNames/Nikon.html

Nikon::Nikon()
{
    nikonMakerHash[1] = "Nikon Makernote version";
    nikonMakerHash[2] = "ISO speed setting";
    nikonMakerHash[3] = "Color mode";
    nikonMakerHash[4] = "Image quality setting";
    nikonMakerHash[5] = "White balance";
    nikonMakerHash[6] = "Image sharpening setting";
    nikonMakerHash[7] = "Focus mode";
    nikonMakerHash[8] = "Flash setting";
    nikonMakerHash[9] = "Flash device";
    nikonMakerHash[10] = "Unknown";
    nikonMakerHash[11] = "White balance bias";
    nikonMakerHash[12] = "WB RB levels";
    nikonMakerHash[13] = "Program shift";
    nikonMakerHash[14] = "Exposure difference";
    nikonMakerHash[15] = "ISO selection";
    nikonMakerHash[16] = "Data dump";
    nikonMakerHash[17] = "Offset to an IFD containing a preview image";
    nikonMakerHash[18] = "Flash compensation setting";
    nikonMakerHash[19] = "ISO setting";
    nikonMakerHash[22] = "Image boundary";
    nikonMakerHash[23] = "Flash exposure comp";
    nikonMakerHash[24] = "Flash bracket compensation applied";
    nikonMakerHash[25] = "AE bracket compensation applied";
    nikonMakerHash[26] = "Image processing";
    nikonMakerHash[27] = "Crop high speed";
    nikonMakerHash[28] = "Exposure tuning";
    nikonMakerHash[29] = "Serial Number";
    nikonMakerHash[30] = "Color space";
    nikonMakerHash[31] = "VR info";
    nikonMakerHash[32] = "Image authentication";
    nikonMakerHash[34] = "ActiveD-lighting";
    nikonMakerHash[35] = "Picture control";
    nikonMakerHash[36] = "World time";
    nikonMakerHash[37] = "ISO info";
    nikonMakerHash[42] = "Vignette control";
    nikonMakerHash[128] = "Image adjustment setting";
    nikonMakerHash[129] = "Tone compensation";
    nikonMakerHash[130] = "Auxiliary lens adapter";
    nikonMakerHash[131] = "Lens type";
    nikonMakerHash[132] = "Lens";
    nikonMakerHash[133] = "Manual focus distance";
    nikonMakerHash[134] = "Digital zoom setting";
    nikonMakerHash[135] = "Mode of flash used";
    nikonMakerHash[136] = "AF info";
    nikonMakerHash[137] = "Shooting mode";
    nikonMakerHash[138] = "Auto bracket release";
    nikonMakerHash[139] = "Lens FStops";
    nikonMakerHash[140] = "Contrast curve";
    nikonMakerHash[141] = "Color hue";
    nikonMakerHash[143] = "Scene mode";
    nikonMakerHash[144] = "Light source";
    nikonMakerHash[145] = "Shot info";
    nikonMakerHash[146] = "Hue adjustment";
    nikonMakerHash[147] = "NEF compression";
    nikonMakerHash[148] = "Saturation";
    nikonMakerHash[149] = "Noise reduction";
    nikonMakerHash[150] = "Linearization table";
    nikonMakerHash[151] = "Color balance";
    nikonMakerHash[152] = "Lens data settings";
    nikonMakerHash[153] = "Raw image center";
    nikonMakerHash[154] = "Sensor pixel size";
    nikonMakerHash[155] = "Unknown";
    nikonMakerHash[156] = "Scene assist";
    nikonMakerHash[158] = "Retouch history";
    nikonMakerHash[159] = "Unknown";
    nikonMakerHash[160] = "Camera serial number";
    nikonMakerHash[162] = "Image data size";
    nikonMakerHash[163] = "Unknown";
    nikonMakerHash[165] = "Image count";
    nikonMakerHash[166] = "Deleted image count";
    nikonMakerHash[167] = "Number of shots taken by camera";
    nikonMakerHash[168] = "Flash info";
    nikonMakerHash[169] = "Image optimization";
    nikonMakerHash[170] = "Saturation";
    nikonMakerHash[171] = "Program variation";
    nikonMakerHash[172] = "Image stabilization";
    nikonMakerHash[173] = "AF response";
    nikonMakerHash[176] = "Multi exposure";
    nikonMakerHash[177] = "High ISO Noise Reduction";
    nikonMakerHash[179] = "Toning effect";
    nikonMakerHash[183] = "AF info 2";
    nikonMakerHash[184] = "File info";
    nikonMakerHash[185] = "AF tune";
    nikonMakerHash[3584] = "PrintIM information";
    nikonMakerHash[3585] = "Capture data";
    nikonMakerHash[3593] = "Capture version";
    nikonMakerHash[3598] = "Capture offsets";
    nikonMakerHash[3600] = "Scan IFD";
    nikonMakerHash[3613] = "ICC profile";
    nikonMakerHash[3614] = "Capture output";

    // https://exiftool.org/TagNames/Nikon.html#LensData00
    // at bottom of page
    nikonLensHash.clear();
    nikonLensHash["0000000000000001"] = "Manual Lens No CPU";
    nikonLensHash["000000000000E112"] = "TC-17E II";
    nikonLensHash["000000000000F10C"] = "TC-14E [II] or Sigma APO Tele Converter 1.4x EX DG or Kenko Teleplus PRO 300 DG 1.4x";
    nikonLensHash["000000000000F218"] = "TC-20E [II] or Sigma APO Tele Converter 2x EX DG or Kenko Teleplus PRO 300 DG 2.0x";
    nikonLensHash["0000484853530001"] = "Loreo 40mm F11-22 3D Lens in a Cap 9005";
    nikonLensHash["00361C2D343C0006"] = "Tamron SP AF 11-18mm f/4.5-5.6 Di II LD Aspherical (IF) (A13)";
    nikonLensHash["003C1F3730300006"] = "Tokina AT-X 124 AF PRO DX (AF 12-24mm f/4)";
    nikonLensHash["003C2B4430300006"] = "Tokina AT-X 17-35 F4 PRO FX (AF 17-35mm f/4)";
    nikonLensHash["003C5C803030000E"] = "Tokina AT-X 70-200 F4 FX VCM-S (AF 70-200mm f/4)";
    nikonLensHash["003E80A0383F0002"] = "Tamron SP AF 200-500mm f/5-6.3 Di LD (IF) (A08)";
    nikonLensHash["003F2D802B400006"] = "Tamron AF 18-200mm f/3.5-6.3 XR Di II LD Aspherical (IF) (A14)";
    nikonLensHash["003F2D802C400006"] = "Tamron AF 18-200mm f/3.5-6.3 XR Di II LD Aspherical (IF) Macro (A14)";
    nikonLensHash["003F80A0383F0002"] = "Tamron SP AF 200-500mm f/5-6.3 Di (A08)";
    nikonLensHash["004011112C2C0000"] = "Samyang 8mm f/3.5 Fish-Eye";
    nikonLensHash["0040182B2C340006"] = "Tokina AT-X 107 AF DX Fisheye (AF 10-17mm f/3.5-4.5)";
    nikonLensHash["00402A722C3C0006"] = "Tokina AT-X 16.5-135 DX (AF 16.5-135mm F3.5-5.6)";
    nikonLensHash["00402B2B2C2C0002"] = "Tokina AT-X 17 AF PRO (AF 17mm f/3.5)";
    nikonLensHash["00402D2D2C2C0000"] = "Carl Zeiss Distagon T* 3.5/18 ZF.2";
    nikonLensHash["00402D802C400006"] = "Tamron AF 18-200mm f/3.5-6.3 XR Di II LD Aspherical (IF) Macro (A14NII)";
    nikonLensHash["00402D882C400006"] = "Tamron AF 18-250mm f/3.5-6.3 Di II LD Aspherical (IF) Macro (A18NII)";
    nikonLensHash["00402D882C406206"] = "Tamron AF 18-250mm f/3.5-6.3 Di II LD Aspherical (IF) Macro (A18)";
    nikonLensHash["004031312C2C0000"] = "Voigtlander Color Skopar 20mm F3.5 SLII Aspherical";
    nikonLensHash["004037802C3C0002"] = "Tokina AT-X 242 AF (AF 24-200mm f/3.5-5.6)";
    nikonLensHash["004064642C2C0000"] = "Voigtlander APO-Lanthar 90mm F3.5 SLII Close Focus";
    nikonLensHash["00446098343C0002"] = "Tokina AT-X 840 D (AF 80-400mm f/4.5-5.6)";
    nikonLensHash["0047101024240000"] = "Fisheye Nikkor 8mm f/2.8 AiS";
    nikonLensHash["0047252524240002"] = "Tamron SP AF 14mm f/2.8 Aspherical (IF) (69E)";
    nikonLensHash["00473C3C24240000"] = "Nikkor 28mm f/2.8 AiS";
    nikonLensHash["0047444424240006"] = "Tokina AT-X M35 PRO DX (AF 35mm f/2.8 Macro)";
    nikonLensHash["00475380303C0006"] = "Tamron AF 55-200mm f/4-5.6 Di II LD (A15)";
    nikonLensHash["00481C2924240006"] = "Tokina AT-X 116 PRO DX (AF 11-16mm f/2.8)";
    nikonLensHash["0048293C24240006"] = "Tokina AT-X 16-28 AF PRO FX (AF 16-28mm f/2.8)";
    nikonLensHash["0048295024240006"] = "Tokina AT-X 165 PRO DX (AF 16-50mm f/2.8)";
    nikonLensHash["0048323224240000"] = "Carl Zeiss Distagon T* 2.8/21 ZF.2";
    nikonLensHash["0048375C24240006"] = "Tokina AT-X 24-70 F2.8 PRO FX (AF 24-70mm f/2.8)";
    nikonLensHash["00483C3C24240000"] = "Voigtlander Color Skopar 28mm F2.8 SL II";
    nikonLensHash["00483C6024240002"] = "Tokina AT-X 280 AF PRO (AF 28-80mm f/2.8)";
    nikonLensHash["00483C6A24240002"] = "Tamron SP AF 28-105mm f/2.8 LD Aspherical IF (176D)";
    nikonLensHash["0048505018180000"] = "Nikkor H 50mm f/2";
    nikonLensHash["0048507224240006"] = "Tokina AT-X 535 PRO DX (AF 50-135mm f/2.8)";
    nikonLensHash["00485C803030000E"] = "Tokina AT-X 70-200 F4 FX VCM-S (AF 70-200mm f/4)";
    nikonLensHash["00485C8E303C0006"] = "Tamron AF 70-300mm f/4-5.6 Di LD Macro 1:2 (A17NII)";
    nikonLensHash["0048686824240000"] = "Series E 100mm f/2.8";
    nikonLensHash["0048808030300000"] = "Nikkor 200mm f/4 AiS";
    nikonLensHash["00493048222B0002"] = "Tamron SP AF 20-40mm f/2.7-3.5 (166D)";
    nikonLensHash["004C6A6A20200000"] = "Nikkor 105mm f/2.5 AiS";
    nikonLensHash["004C7C7C2C2C0002"] = "Tamron SP AF 180mm f/3.5 Di Model (B01)";
    nikonLensHash["00532B5024240006"] = "Tamron SP AF 17-50mm f/2.8 XR Di II LD Aspherical (IF) (A16)";
    nikonLensHash["00542B5024240006"] = "Tamron SP AF 17-50mm f/2.8 XR Di II LD Aspherical (IF) (A16NII)";
    nikonLensHash["0054383818180000"] = "Carl Zeiss Distagon T* 2/25 ZF.2";
    nikonLensHash["00543C3C18180000"] = "Carl Zeiss Distagon T* 2/28 ZF.2";
    nikonLensHash["005444440C0C0000"] = "Carl Zeiss Distagon T* 1.4/35 ZF.2";
    nikonLensHash["0054444418180000"] = "Carl Zeiss Distagon T* 2/35 ZF.2";
    nikonLensHash["0054484818180000"] = "Voigtlander Ultron 40mm F2 SLII Aspherical";
    nikonLensHash["005450500C0C0000"] = "Carl Zeiss Planar T* 1.4/50 ZF.2";
    nikonLensHash["0054505018180000"] = "Carl Zeiss Makro-Planar T* 2/50 ZF.2";
    nikonLensHash["005453530C0C0000"] = "Zeiss Otus 1.4/55";
    nikonLensHash["005455550C0C0000"] = "Voigtlander Nokton 58mm F1.4 SLII";
    nikonLensHash["0054565630300000"] = "Coastal Optical Systems 60mm 1:4 UV-VIS-IR Macro Apo";
    nikonLensHash["005462620C0C0000"] = "Carl Zeiss Planar T* 1.4/85 ZF.2";
    nikonLensHash["0054686818180000"] = "Carl Zeiss Makro-Planar T* 2/100 ZF.2";
    nikonLensHash["0054686824240002"] = "Tokina AT-X M100 AF PRO D (AF 100mm f/2.8 Macro)";
    nikonLensHash["0054727218180000"] = "Carl Zeiss Apo Sonnar T* 2/135 ZF.2";
    nikonLensHash["00548E8E24240002"] = "Tokina AT-X 300 AF PRO (AF 300mm f/2.8)";
    nikonLensHash["0057505014140000"] = "Nikkor 50mm f/1.8 AI";
    nikonLensHash["0058646420200000"] = "Soligor C/D Macro MC 90mm f/2.5";
    nikonLensHash["0100000000000200"] = "TC-16A";
    nikonLensHash["0100000000000800"] = "TC-16A";
    nikonLensHash["015462620C0C0000"] = "Zeiss Otus 1.4/85";
    nikonLensHash["0158505014140200"] = "AF Nikkor 50mm f/1.8";
    nikonLensHash["0158505014140500"] = "AF Nikkor 50mm f/1.8";
    nikonLensHash["022F98983D3D0200"] = "Sigma APO 400mm F5.6";
    nikonLensHash["0234A0A044440200"] = "Sigma APO 500mm F7.2";
    nikonLensHash["02375E8E353D0200"] = "Sigma 75-300mm F4.5-5.6 APO";
    nikonLensHash["0237A0A034340200"] = "Sigma APO 500mm F4.5";
    nikonLensHash["023A3750313D0200"] = "Sigma 24-50mm F4-5.6 UC";
    nikonLensHash["023A5E8E323D0200"] = "Sigma 75-300mm F4.0-5.6";
    nikonLensHash["023B4461303D0200"] = "Sigma 35-80mm F4-5.6";
    nikonLensHash["023CB0B03C3C0200"] = "Sigma APO 800mm F5.6";
    nikonLensHash["023F24242C2C0200"] = "Sigma 14mm F3.5";
    nikonLensHash["023F3C5C2D350200"] = "Sigma 28-70mm F3.5-4.5 UC";
    nikonLensHash["0240445C2C340200"] = "Exakta AF 35-70mm 1:3.5-4.5 MC";
    nikonLensHash["024044732B360200"] = "Sigma 35-135mm F3.5-4.5 a";
    nikonLensHash["02405C822C350200"] = "Sigma APO 70-210mm F3.5-4.5";
    nikonLensHash["0242445C2A340200"] = "AF Zoom-Nikkor 35-70mm f/3.3-4.5";
    nikonLensHash["0242445C2A340800"] = "AF Zoom-Nikkor 35-70mm f/3.3-4.5";
    nikonLensHash["0246373725250200"] = "Sigma 24mm F2.8 Super Wide II Macro";
    nikonLensHash["02463C5C25250200"] = "Sigma 28-70mm F2.8";
    nikonLensHash["02465C8225250200"] = "Sigma 70-210mm F2.8 APO";
    nikonLensHash["0248505024240200"] = "Sigma Macro 50mm F2.8";
    nikonLensHash["0248656524240200"] = "Sigma Macro 90mm F2.8";
    nikonLensHash["03435C8135350200"] = "Soligor AF C/D Zoom UMCS 70-210mm 1:4.5";
    nikonLensHash["03485C8130300200"] = "AF Zoom-Nikkor 70-210mm f/4";
    nikonLensHash["04483C3C24240300"] = "AF Nikkor 28mm f/2.8";
    nikonLensHash["055450500C0C0400"] = "AF Nikkor 50mm f/1.4";
    nikonLensHash["063F68682C2C0600"] = "Cosina AF 100mm F3.5 Macro";
    nikonLensHash["0654535324240600"] = "AF Micro-Nikkor 55mm f/2.8";
    nikonLensHash["07363D5F2C3C0300"] = "Cosina AF Zoom 28-80mm F3.5-5.6 MC Macro";
    nikonLensHash["073E30432D350300"] = "Soligor AF Zoom 19-35mm 1:3.5-4.5 MC";
    nikonLensHash["07402F442C340302"] = "Tamron AF 19-35mm f/3.5-4.5 (A10)";
    nikonLensHash["074030452D350302"] = "Tamron AF 19-35mm f/3.5-4.5 (A10)";
    nikonLensHash["07403C5C2C350300"] = "Tokina AF 270 II (AF 28-70mm f/3.5-4.5)";
    nikonLensHash["07403C622C340300"] = "AF Zoom-Nikkor 28-85mm f/3.5-4.5";
    nikonLensHash["07462B4424300302"] = "Tamron SP AF 17-35mm f/2.8-4 Di LD Aspherical (IF) (A05)";
    nikonLensHash["07463D6A252F0300"] = "Cosina AF Zoom 28-105mm F2.8-3.8 MC";
    nikonLensHash["07473C5C25350300"] = "Tokina AF 287 SD (AF 28-70mm f/2.8-4.5)";
    nikonLensHash["07483C5C24240300"] = "Tokina AT-X 287 AF (AF 28-70mm f/2.8)";
    nikonLensHash["0840446A2C340400"] = "AF Zoom-Nikkor 35-105mm f/3.5-4.5";
    nikonLensHash["0948373724240400"] = "AF Nikkor 24mm f/2.8";
    nikonLensHash["0A488E8E24240300"] = "AF Nikkor 300mm f/2.8 IF-ED";
    nikonLensHash["0A488E8E24240500"] = "AF Nikkor 300mm f/2.8 IF-ED N";
    nikonLensHash["0B3E3D7F2F3D0E00"] = "Tamron AF 28-200mm f/3.8-5.6 (71D)";
    nikonLensHash["0B3E3D7F2F3D0E02"] = "Tamron AF 28-200mm f/3.8-5.6D (171D)";
    nikonLensHash["0B487C7C24240500"] = "AF Nikkor 180mm f/2.8 IF-ED";
    nikonLensHash["0D4044722C340700"] = "AF Zoom-Nikkor 35-135mm f/3.5-4.5";
    nikonLensHash["0E485C8130300500"] = "AF Zoom-Nikkor 70-210mm f/4";
    nikonLensHash["0E4A3148232D0E02"] = "Tamron SP AF 20-40mm f/2.7-3.5 (166D)";
    nikonLensHash["0F58505014140500"] = "AF Nikkor 50mm f/1.8 N";
    nikonLensHash["103D3C602C3CD202"] = "Tamron AF 28-80mm f/3.5-5.6 Aspherical (177D)";
    nikonLensHash["10488E8E30300800"] = "AF Nikkor 300mm f/4 IF-ED";
    nikonLensHash["1148445C24240800"] = "AF Zoom-Nikkor 35-70mm f/2.8";
    nikonLensHash["1148445C24241500"] = "AF Zoom-Nikkor 35-70mm f/2.8";
    nikonLensHash["12365C81353D0900"] = "Cosina AF Zoom 70-210mm F4.5-5.6 MC Macro";
    nikonLensHash["1236699735420900"] = "Soligor AF Zoom 100-400mm 1:4.5-6.7 MC";
    nikonLensHash["1238699735420902"] = "Promaster Spectrum 7 100-400mm F4.5-6.7";
    nikonLensHash["12395C8E343D0802"] = "Cosina AF Zoom 70-300mm F4.5-5.6 MC Macro";
    nikonLensHash["123B688D3D430902"] = "Cosina AF Zoom 100-300mm F5.6-6.7 MC Macro";
    nikonLensHash["123B98983D3D0900"] = "Tokina AT-X 400 AF SD (AF 400mm f/5.6)";
    nikonLensHash["123D3C802E3CDF02"] = "Tamron AF 28-200mm f/3.8-5.6 AF Aspherical LD (IF) (271D)";
    nikonLensHash["12445E8E343C0900"] = "Tokina AF 730 (AF 75-300mm F4.5-5.6)";
    nikonLensHash["12485C81303C0900"] = "AF Nikkor 70-210mm f/4-5.6";
    nikonLensHash["124A5C81313D0900"] = "Soligor AF C/D Auto Zoom+Macro 70-210mm 1:4-5.6 UMCS";
    nikonLensHash["134237502A340B00"] = "AF Zoom-Nikkor 24-50mm f/3.3-4.5";
    nikonLensHash["1448608024240B00"] = "AF Zoom-Nikkor 80-200mm f/2.8 ED";
    nikonLensHash["1448688E30300B00"] = "Tokina AT-X 340 AF (AF 100-300mm f/4)";
    nikonLensHash["1454608024240B00"] = "Tokina AT-X 828 AF (AF 80-200mm f/2.8)";
    nikonLensHash["154C626214140C00"] = "AF Nikkor 85mm f/1.8";
    nikonLensHash["173CA0A030300F00"] = "Nikkor 500mm f/4 P ED IF";
    nikonLensHash["173CA0A030301100"] = "Nikkor 500mm f/4 P ED IF";
    nikonLensHash["184044722C340E00"] = "AF Zoom-Nikkor 35-135mm f/3.5-4.5 N";
    nikonLensHash["1A54444418181100"] = "AF Nikkor 35mm f/2";
    nikonLensHash["1B445E8E343C1000"] = "AF Zoom-Nikkor 75-300mm f/4.5-5.6";
    nikonLensHash["1C48303024241200"] = "AF Nikkor 20mm f/2.8";
    nikonLensHash["1D42445C2A341200"] = "AF Zoom-Nikkor 35-70mm f/3.3-4.5 N";
    nikonLensHash["1E54565624241300"] = "AF Micro-Nikkor 60mm f/2.8";
    nikonLensHash["1E5D646420201300"] = "Tamron SP AF 90mm f/2.5 (52E)";
    nikonLensHash["1F546A6A24241400"] = "AF Micro-Nikkor 105mm f/2.8";
    nikonLensHash["203C80983D3D1E02"] = "Tamron AF 200-400mm f/5.6 LD IF (75D)";
    nikonLensHash["2048608024241500"] = "AF Zoom-Nikkor 80-200mm f/2.8 ED";
    nikonLensHash["205A646420201400"] = "Tamron SP AF 90mm f/2.5 Macro (152E)";
    nikonLensHash["21403C5C2C341600"] = "AF Zoom-Nikkor 28-70mm f/3.5-4.5";
    nikonLensHash["21568E8E24241400"] = "Tamron SP AF 300mm f/2.8 LD-IF (60E)";
    nikonLensHash["2248727218181600"] = "AF DC-Nikkor 135mm f/2";
    nikonLensHash["225364642424E002"] = "Tamron SP AF 90mm f/2.8 Macro 1:1 (72E)";
    nikonLensHash["2330BECA3C481700"] = "Zoom-Nikkor 1200-1700mm f/5.6-8 P ED IF";
    nikonLensHash["24446098343C1A02"] = "Tokina AT-X 840 AF-II (AF 80-400mm f/4.5-5.6)";
    nikonLensHash["2448608024241A02"] = "AF Zoom-Nikkor 80-200mm f/2.8D ED";
    nikonLensHash["2454608024241A02"] = "Tokina AT-X 828 AF PRO (AF 80-200mm f/2.8)";
    nikonLensHash["2544448E34421B02"] = "Tokina AF 353 (AF 35-300mm f/4.5-6.7)";
    nikonLensHash["25483C5C24241B02"] = "AT-X 270 AF PRO II (AF 28-70mm f/2.6-2.8)";
    nikonLensHash["25483C5C24241B02"] = "AT-X 287 AF PRO SV (AF 28-70mm f/2.8)";
    nikonLensHash["25483C5C24241B02"] = "Tokina AT-X 287 AF PRO SV (AF 28-70mm f/2.8)";
    nikonLensHash["2548445C24241B02"] = "AF Zoom-Nikkor 35-70mm f/2.8D";
    nikonLensHash["2548445C24243A02"] = "AF Zoom-Nikkor 35-70mm f/2.8D";
    nikonLensHash["2548445C24245202"] = "AF Zoom-Nikkor 35-70mm f/2.8D";
    nikonLensHash["263C5480303C1C06"] = "Sigma 55-200mm F4-5.6 DC";
    nikonLensHash["263C5C82303C1C02"] = "Sigma 70-210mm F4-5.6 UC-II";
    nikonLensHash["263C5C8E303C1C02"] = "Sigma 70-300mm F4-5.6 DG Macro";
    nikonLensHash["263C98983C3C1C02"] = "Sigma APO Tele Macro 400mm F5.6";
    nikonLensHash["263D3C802F3D1C02"] = "Sigma 28-300mm F3.8-5.6 Aspherical";
    nikonLensHash["263E3C6A2E3C1C02"] = "Sigma 28-105mm F3.8-5.6 UC-III Aspherical IF";
    nikonLensHash["2640273F2C341C02"] = "Sigma 15-30mm F3.5-4.5 EX DG Aspherical DF";
    nikonLensHash["26402D442B341C02"] = "Sigma 18-35mm F3.5-4.5 Aspherical";
    nikonLensHash["26402D502C3C1C06"] = "Sigma 18-50mm F3.5-5.6 DC";
    nikonLensHash["26402D702B3C1C06"] = "Sigma 18-125mm F3.5-5.6 DC";
    nikonLensHash["26402D802C401C06"] = "Sigma 18-200mm F3.5-6.3 DC";
    nikonLensHash["2640375C2C3C1C02"] = "Sigma 24-70mm F3.5-5.6 Aspherical HF";
    nikonLensHash["26403C5C2C341C02"] = "AF Zoom-Nikkor 28-70mm f/3.5-4.5D";
    nikonLensHash["26403C602C3C1C02"] = "Sigma 28-80mm F3.5-5.6 Mini Zoom Macro II Aspherical";
    nikonLensHash["26403C652C3C1C02"] = "Sigma 28-90mm F3.5-5.6 Macro";
    nikonLensHash["26403C802B3C1C02"] = "Sigma 28-200mm F3.5-5.6 Compact Aspherical Hyperzoom Macro";
    nikonLensHash["26403C802C3C1C02"] = "Sigma 28-200mm F3.5-5.6 Compact Aspherical Hyperzoom Macro";
    nikonLensHash["26403C8E2C401C02"] = "Sigma 28-300mm F3.5-6.3 Macro";
    nikonLensHash["26407BA034401C02"] = "Sigma APO 170-500mm F5-6.3 Aspherical RF";
    nikonLensHash["26413C8E2C401C02"] = "Sigma 28-300mm F3.5-6.3 DG Macro";
    nikonLensHash["26447398343C1C02"] = "Sigma 135-400mm F4.5-5.6 APO Aspherical";
    nikonLensHash["2648111130301C02"] = "Sigma 8mm F4 EX Circular Fisheye";
    nikonLensHash["2648272724241C02"] = "Sigma 15mm F2.8 EX Diagonal Fisheye";
    nikonLensHash["26482D5024241C06"] = "Sigma 18-50mm F2.8 EX DC";
    nikonLensHash["2648314924241C02"] = "Sigma 20-40mm F2.8";
    nikonLensHash["2648375624241C02"] = "Sigma 24-60mm F2.8 EX DG";
    nikonLensHash["26483C5C24241C06"] = "Sigma 28-70mm F2.8 EX DG";
    nikonLensHash["26483C5C24301C02"] = "Sigma 28-70mm F2.8-4 DG";
    nikonLensHash["26483C6A24301C02"] = "Sigma 28-105mm F2.8-4 Aspherical";
    nikonLensHash["26488E8E30301C02"] = "Sigma APO Tele Macro 300mm F4";
    nikonLensHash["26542B4424301C02"] = "Sigma 17-35mm F2.8-4 EX Aspherical";
    nikonLensHash["2654375C24241C02"] = "Sigma 24-70mm F2.8 EX DG Macro";
    nikonLensHash["2654377324341C02"] = "Sigma 24-135mm F2.8-4.5";
    nikonLensHash["26543C5C24241C02"] = "Sigma 28-70mm F2.8 EX";
    nikonLensHash["2658313114141C02"] = "Sigma 20mm F1.8 EX DG Aspherical RF";
    nikonLensHash["2658373714141C02"] = "Sigma 24mm F1.8 EX DG Aspherical Macro";
    nikonLensHash["26583C3C14141C02"] = "Sigma 28mm F1.8 EX DG Aspherical Macro";
    nikonLensHash["27488E8E24241D02"] = "AF-I Nikkor 300mm f/2.8D IF-ED";
    nikonLensHash["27488E8E2424E102"] = "AF-I Nikkor 300mm f/2.8D IF-ED + TC-17E";
    nikonLensHash["27488E8E2424F102"] = "AF-I Nikkor 300mm f/2.8D IF-ED + TC-14E";
    nikonLensHash["27488E8E2424F202"] = "AF-I Nikkor 300mm f/2.8D IF-ED + TC-20E";
    nikonLensHash["27488E8E30301D02"] = "Tokina AT-X 304 AF (AF 300mm f/4.0)";
    nikonLensHash["27548E8E24241D02"] = "Tamron SP AF 300mm f/2.8 LD-IF (360E)";
    nikonLensHash["283CA6A630301D02"] = "AF-I Nikkor 600mm f/4D IF-ED";
    nikonLensHash["283CA6A63030E102"] = "AF-I Nikkor 600mm f/4D IF-ED + TC-17E";
    nikonLensHash["283CA6A63030F102"] = "AF-I Nikkor 600mm f/4D IF-ED + TC-14E";
    nikonLensHash["283CA6A63030F202"] = "AF-I Nikkor 600mm f/4D IF-ED + TC-20E";
    nikonLensHash["2A543C3C0C0C2602"] = "AF Nikkor 28mm f/1.4D";
    nikonLensHash["2B3C4460303C1F02"] = "AF Zoom-Nikkor 35-80mm f/4-5.6D";
    nikonLensHash["2C486A6A18182702"] = "AF DC-Nikkor 105mm f/2D";
    nikonLensHash["2D48808030302102"] = "AF Micro-Nikkor 200mm f/4D IF-ED";
    nikonLensHash["2E485C82303C2202"] = "AF Nikkor 70-210mm f/4-5.6D";
    nikonLensHash["2E485C82303C2802"] = "AF Nikkor 70-210mm f/4-5.6D";
    nikonLensHash["2F4030442C342902"] = "AF 193 (AF 19-35mm f/3.5-4.5)";
    nikonLensHash["2F4030442C342902"] = "AF 235 II (AF 20-35mm f/3.5-4.5)";
    nikonLensHash["2F4030442C342902"] = "Tokina AF 235 II (AF 20-35mm f/3.5-4.5)";
    nikonLensHash["2F48304424242902"] = "AF Zoom-Nikkor 20-35mm f/2.8D IF";
    nikonLensHash["2F48304424242902"] = "AF Zoom-Nikkor 20-35mm f/2.8D IF";
    nikonLensHash["2F48304424242902"] = "AT-X 235 AF PRO (AF 20-35mm f/2.8)";
    nikonLensHash["3048989824242402"] = "AF-I Nikkor 400mm f/2.8D IF-ED";
    nikonLensHash["304898982424E102"] = "AF-I Nikkor 400mm f/2.8D IF-ED + TC-17E";
    nikonLensHash["304898982424F102"] = "AF-I Nikkor 400mm f/2.8D IF-ED + TC-14E";
    nikonLensHash["304898982424F202"] = "AF-I Nikkor 400mm f/2.8D IF-ED + TC-20E";
    nikonLensHash["3154565624242502"] = "AF Micro-Nikkor 60mm f/2.8D";
    nikonLensHash["3253646424243502"] = "Tamron SP AF 90mm f/2.8 [Di] Macro 1:1 (172E/272E)";
    nikonLensHash["3254505024243502"] = "Sigma Macro 50mm F2.8 EX DG";
    nikonLensHash["32546A6A24243502"] = "AF Micro-Nikkor 105mm f/2.8D";
    nikonLensHash["32546A6A24243502"] = "AF Micro-Nikkor 105mm f/2.8D";
    nikonLensHash["32546A6A24243502"] = "Macro 105mm F2.8 EX DG";
    nikonLensHash["33482D2D24243102"] = "AF Nikkor 18mm f/2.8D";
    nikonLensHash["33543C5E24246202"] = "Tamron SP AF 28-75mm f/2.8 XR Di LD Aspherical (IF) Macro (A09)";
    nikonLensHash["3448292924243202"] = "AF Fisheye Nikkor 16mm f/2.8D";
    nikonLensHash["353CA0A030303302"] = "AF-I Nikkor 500mm f/4D IF-ED";
    nikonLensHash["353CA0A03030E102"] = "AF-I Nikkor 500mm f/4D IF-ED + TC-17E";
    nikonLensHash["353CA0A03030F102"] = "AF-I Nikkor 500mm f/4D IF-ED + TC-14E";
    nikonLensHash["353CA0A03030F202"] = "AF-I Nikkor 500mm f/4D IF-ED + TC-20E";
    nikonLensHash["3648373724243402"] = "AF Nikkor 24mm f/2.8D";
    nikonLensHash["3748303024243602"] = "AF Nikkor 20mm f/2.8D";
    nikonLensHash["384C626214143702"] = "AF Nikkor 85mm f/1.8D";
    nikonLensHash["3A403C5C2C343902"] = "AF Zoom-Nikkor 28-70mm f/3.5-4.5D";
    nikonLensHash["3B48445C24243A02"] = "AF Zoom-Nikkor 35-70mm f/2.8D N";
    nikonLensHash["3C48608024243B02"] = "AF Zoom-Nikkor 80-200mm f/2.8D ED";
    nikonLensHash["3D3C4460303C3E02"] = "AF Zoom-Nikkor 35-80mm f/4-5.6D";
    nikonLensHash["3E483C3C24243D02"] = "AF Nikkor 28mm f/2.8D";
    nikonLensHash["3F40446A2C344502"] = "AF Zoom-Nikkor 35-105mm f/3.5-4.5D";
    nikonLensHash["41487C7C24244302"] = "AF Nikkor 180mm f/2.8D IF-ED";
    nikonLensHash["4254444418184402"] = "AF Nikkor 35mm f/2D";
    nikonLensHash["435450500C0C4602"] = "AF Nikkor 50mm f/1.4D";
    nikonLensHash["44446080343C4702"] = "AF Zoom-Nikkor 80-200mm f/4.5-5.6D";
    nikonLensHash["453D3C602C3C4802"] = "Tamron AF 28-80mm f/3.5-5.6 Aspherical (177D)";
    nikonLensHash["45403C602C3C4802"] = "AF Zoom-Nikkor 28-80mm f/3.5-5.6D";
    nikonLensHash["454137722C3C4802"] = "Tamron SP AF 24-135mm f/3.5-5.6 AD Aspherical (IF) Macro (190D)";
    nikonLensHash["463C4460303C4902"] = "AF Zoom-Nikkor 35-80mm f/4-5.6D N";
    nikonLensHash["474237502A344A02"] = "AF Zoom-Nikkor 24-50mm f/3.3-4.5D";
    nikonLensHash["48381F37343C4B06"] = "Sigma 12-24mm F4.5-5.6 EX DG Aspherical HSM";
    nikonLensHash["483C1931303C4B06"] = "Sigma 10-20mm F4-5.6 EX DC HSM";
    nikonLensHash["483C50A030404B02"] = "Sigma 50-500mm F4-6.3 EX APO RF HSM";
    nikonLensHash["483C8EB03C3C4B02"] = "Sigma APO 300-800mm F5.6 EX DG HSM";
    nikonLensHash["483CB0B03C3C4B02"] = "Sigma APO 800mm F5.6 EX HSM";
    nikonLensHash["4844A0A034344B02"] = "Sigma APO 500mm F4.5 EX HSM";
    nikonLensHash["4848242424244B02"] = "Sigma 14mm F2.8 EX Aspherical HSM";
    nikonLensHash["48482B4424304B06"] = "Sigma 17-35mm F2.8-4 EX DG Aspherical HSM";
    nikonLensHash["4848688E30304B02"] = "Sigma APO 100-300mm F4 EX IF HSM";
    nikonLensHash["4848767624244B06"] = "Sigma APO Macro 150mm F2.8 EX DG HSM";
    nikonLensHash["48488E8E24244B02"] = "300mm f/2.8D IF-ED";
    nikonLensHash["48488E8E2424E102"] = "300mm f/2.8D IF-ED + TC-17E";
    nikonLensHash["48488E8E2424F102"] = "300mm f/2.8D IF-ED + TC-14E";
    nikonLensHash["48488E8E2424F202"] = "300mm f/2.8D IF-ED + TC-20E";
    nikonLensHash["484C7C7C2C2C4B02"] = "Sigma APO Macro 180mm F3.5 EX DG HSM";
    nikonLensHash["484C7D7D2C2C4B02"] = "Sigma APO Macro 180mm F3.5 EX DG HSM";
    nikonLensHash["48543E3E0C0C4B06"] = "Sigma 30mm F1.4 EX DC HSM";
    nikonLensHash["48545C8024244B02"] = "Sigma 70-200mm F2.8 EX APO IF HSM";
    nikonLensHash["48546F8E24244B02"] = "Sigma APO 120-300mm F2.8 EX DG HSM";
    nikonLensHash["48548E8E24244B02"] = "Sigma APO 300mm F2.8 EX DG HSM";
    nikonLensHash["493CA6A630304C02"] = "600mm f/4D IF-ED";
    nikonLensHash["493CA6A63030E102"] = "600mm f/4D IF-ED + TC-17E";
    nikonLensHash["493CA6A63030F102"] = "600mm f/4D IF-ED + TC-14E";
    nikonLensHash["493CA6A63030F202"] = "600mm f/4D IF-ED + TC-20E";
    nikonLensHash["4A4011112C0C4D02"] = "Samyang 8mm f/3.5 Fish-Eye CS";
    nikonLensHash["4A481E1E240C4D02"] = "Samyang 12mm f/2.8 ED AS NCS Fish-Eye";
    nikonLensHash["4A482424240C4D02"] = "Samyang AE 14mm f/2.8 ED AS IF UMC";
    nikonLensHash["4A4C24241E6C4D06"] = "14mm f/2.4 Premium";
    nikonLensHash["4A542929180C4D02"] = "Samyang 16mm f/2.0 ED AS UMC CS";
    nikonLensHash["4A5462620C0C4D02"] = "AF Nikkor 85mm f/1.4D IF";
    nikonLensHash["4A6036360C0C4D02"] = "Samyang 24mm f/1.4 ED AS UMC";
    nikonLensHash["4A6044440C0C4D02"] = "Samyang 35mm f/1.4 AS UMC";
    nikonLensHash["4A6062620C0C4D02"] = "Samyang AE 85mm f/1.4 AS IF UMC";
    nikonLensHash["4B3CA0A030304E02"] = "500mm f/4D IF-ED";
    nikonLensHash["4B3CA0A03030E102"] = "500mm f/4D IF-ED + TC-17E";
    nikonLensHash["4B3CA0A03030F102"] = "500mm f/4D IF-ED + TC-14E";
    nikonLensHash["4B3CA0A03030F202"] = "500mm f/4D IF-ED + TC-20E";
    nikonLensHash["4C40376E2C3C4F02"] = "AF Zoom-Nikkor 24-120mm f/3.5-5.6D IF";
    nikonLensHash["4D3E3C802E3C6202"] = "Tamron AF 28-200mm f/3.8-5.6 XR Aspherical (IF) Macro (A03N)";
    nikonLensHash["4D403C802C3C6202"] = "AF Zoom-Nikkor 28-200mm f/3.5-5.6D IF";
    nikonLensHash["4D413C8E2B406202"] = "Tamron AF 28-300mm f/3.5-6.3 XR Di LD Aspherical (IF) (A061)";
    nikonLensHash["4D413C8E2C406202"] = "Tamron AF 28-300mm f/3.5-6.3 XR LD Aspherical (IF) (185D)";
    nikonLensHash["4E48727218185102"] = "AF DC-Nikkor 135mm f/2D";
    nikonLensHash["4F40375C2C3C5306"] = "IX-Nikkor 24-70mm f/3.5-5.6";
    nikonLensHash["5048567C303C5406"] = "IX-Nikkor 60-180mm f/4-5.6";
    nikonLensHash["5254444418180000"] = "Zeiss Milvus 35mm f/2";
    nikonLensHash["5348608024245702"] = "AF Zoom-Nikkor 80-200mm f/2.8D ED";
    nikonLensHash["5348608024246002"] = "AF Zoom-Nikkor 80-200mm f/2.8D ED";
    nikonLensHash["535450500C0C0000"] = "Zeiss Milvus 50mm f/1.4";
    nikonLensHash["54445C7C343C5802"] = "AF Zoom-Micro Nikkor 70-180mm f/4.5-5.6D ED";
    nikonLensHash["54445C7C343C6102"] = "AF Zoom-Micro Nikkor 70-180mm f/4.5-5.6D ED";
    nikonLensHash["5454505018180000"] = "Zeiss Milvus 50mm f/2 Macro";
    nikonLensHash["555462620C0C0000"] = "Zeiss Milvus 85mm f/1.4";
    nikonLensHash["563C5C8E303C1C02"] = "Sigma 70-300mm F4-5.6 APO Macro Super II";
    nikonLensHash["56485C8E303C5A02"] = "AF Zoom-Nikkor 70-300mm f/4-5.6D ED";
    nikonLensHash["5654686818180000"] = "Zeiss Milvus 100mm f/2 Macro";
    nikonLensHash["5948989824245D02"] = "400mm f/2.8D IF-ED";
    nikonLensHash["594898982424E102"] = "400mm f/2.8D IF-ED + TC-17E";
    nikonLensHash["594898982424F102"] = "400mm f/2.8D IF-ED + TC-14E";
    nikonLensHash["594898982424F202"] = "400mm f/2.8D IF-ED + TC-20E";
    nikonLensHash["5A3C3E56303C5E06"] = "IX-Nikkor 30-60mm f/4-5.6";
    nikonLensHash["5B44567C343C5F06"] = "IX-Nikkor 60-180mm f/4.5-5.6";
    nikonLensHash["5D483C5C24246302"] = "AF-S Zoom-Nikkor 28-70mm f/2.8D IF-ED";
    nikonLensHash["5E48608024246402"] = "AF-S Zoom-Nikkor 80-200mm f/2.8D IF-ED";
    nikonLensHash["5F403C6A2C346502"] = "AF Zoom-Nikkor 28-105mm f/3.5-4.5D IF";
    nikonLensHash["60403C602C3C6602"] = "AF Zoom-Nikkor 28-80mm f/3.5-5.6D";
    nikonLensHash["61445E86343C6702"] = "AF Zoom-Nikkor 75-240mm f/4.5-5.6D";
    nikonLensHash["63482B4424246802"] = "17-35mm f/2.8D IF-ED";
    nikonLensHash["6400626224246A02"] = "PC Micro-Nikkor 85mm f/2.8D";
    nikonLensHash["65446098343C6B0A"] = "AF VR Zoom-Nikkor 80-400mm f/4.5-5.6D ED";
    nikonLensHash["66402D442C346C02"] = "AF Zoom-Nikkor 18-35mm f/3.5-4.5D IF-ED";
    nikonLensHash["6748376224306D02"] = "AF Zoom-Nikkor 24-85mm f/2.8-4D IF";
    nikonLensHash["6754375C24241C02"] = "Sigma 24-70mm F2.8 EX DG Macro";
    nikonLensHash["68423C602A3C6E06"] = "AF Zoom-Nikkor 28-80mm f/3.3-5.6G";
    nikonLensHash["69475C8E303C0002"] = "Tamron AF 70-300mm f/4-5.6 Di LD Macro 1:2";
    nikonLensHash["69485C8E303C6F02"] = "Tamron AF 70-300mm f/4-5.6 LD Macro 1:2";
    nikonLensHash["69485C8E303C6F06"] = "AF Zoom-Nikkor 70-300mm f/4-5.6G";
    nikonLensHash["6A488E8E30307002"] = "300mm f/4D IF-ED";
    nikonLensHash["6B48242424247102"] = "AF Nikkor ED 14mm f/2.8D";
    nikonLensHash["6D488E8E24247302"] = "300mm f/2.8D IF-ED II";
    nikonLensHash["6E48989824247402"] = "400mm f/2.8D IF-ED II";
    nikonLensHash["6F3CA0A030307502"] = "500mm f/4D IF-ED II";
    nikonLensHash["703CA6A630307602"] = "600mm f/4D IF-ED II VR";
    nikonLensHash["72484C4C24247700"] = "Nikkor 45mm f/2.8 P";
    nikonLensHash["744037622C347806"] = "AF-S Zoom-Nikkor 24-85mm f/3.5-4.5G IF-ED";
    nikonLensHash["75403C682C3C7906"] = "AF Zoom-Nikkor 28-100mm f/3.5-5.6G";
    nikonLensHash["7658505014147A02"] = "AF Nikkor 50mm f/1.8D";
    nikonLensHash["77446098343C7B0E"] = "Sigma 80-400mm f4.5-5.6 APO DG D OS";
    nikonLensHash["77446198343C7B0E"] = "Sigma 80-400mm F4.5-5.6 EX OS";
    nikonLensHash["77485C8024247B0E"] = "AF-S VR Zoom-Nikkor 70-200mm f/2.8G IF-ED";
    nikonLensHash["7840376E2C3C7C0E"] = "AF-S VR Zoom-Nikkor 24-120mm f/3.5-5.6G IF-ED";
    nikonLensHash["794011112C2C1C06"] = "Sigma 8mm F3.5 EX Circular Fisheye";
    nikonLensHash["79403C802C3C7F06"] = "AF Zoom-Nikkor 28-200mm f/3.5-5.6G IF-ED";
    nikonLensHash["79483C5C24241C06"] = "Sigma 28-70mm F2.8 EX DG";
    nikonLensHash["79485C5C24241C06"] = "Sigma Macro 70mm F2.8 EX DG";
    nikonLensHash["795431310C0C4B06"] = "Sigma 20mm F1.4 DG HSM | A";
    nikonLensHash["7A3B5380303C4B06"] = "Sigma 55-200mm F4-5.6 DC HSM";
    nikonLensHash["7A3C1F3730307E06"] = "AF-S DX Zoom-Nikkor 12-24mm f/4G IF-ED";
    nikonLensHash["7A3C1F3730307E06"] = "AF-S DX Zoom-Nikkor 12-24mm f/4G IF-ED";
    nikonLensHash["7A3C1F3730307E06"] = "AT-X 124 AF PRO DX II (AF 12-24mm f/4)";
    nikonLensHash["7A3C1F3C30307E06"] = "Tokina AT-X 12-28 PRO DX (AF 12-28mm f/4)";
    nikonLensHash["7A402D502C3C4B06"] = "Sigma 18-50mm F3.5-5.6 DC HSM";
    nikonLensHash["7A402D802C404B0E"] = "Sigma 18-200mm F3.5-6.3 DC OS HSM";
    nikonLensHash["7A472B5C24344B06"] = "Sigma 17-70mm F2.8-4.5 DC Macro Asp. IF HSM";
    nikonLensHash["7A47507624244B06"] = "Sigma 50-150mm F2.8 EX APO DC HSM";
    nikonLensHash["7A481C2924247E06"] = "Tokina AT-X 116 PRO DX II (AF 11-16mm f/2.8)";
    nikonLensHash["7A481C3024247E06"] = "Tokina AT-X 11-20 F2.8 PRO DX (AF 11-20mm f/2.8)";
    nikonLensHash["7A482B5C24344B06"] = "Sigma 17-70mm F2.8-4.5 DC Macro Asp. IF HSM";
    nikonLensHash["7A482D5024244B06"] = "Sigma 18-50mm F2.8 EX DC Macro";
    nikonLensHash["7A485C8024244B06"] = "Sigma 70-200mm F2.8 EX APO DG Macro HSM II";
    nikonLensHash["7A546E8E24244B02"] = "Sigma APO 120-300mm F2.8 EX DG HSM";
    nikonLensHash["7B4880983030800E"] = "AF-S VR Zoom-Nikkor 200-400mm f/4G IF-ED";
    nikonLensHash["7D482B5324248206"] = "AF-S DX Zoom-Nikkor 17-55mm f/2.8G IF-ED";
    nikonLensHash["7F402D5C2C348406"] = "AF-S DX Zoom-Nikkor 18-70mm f/3.5-4.5G IF-ED";
    nikonLensHash["7F482B5C24341C06"] = "Sigma 17-70mm F2.8-4.5 DC Macro Asp. IF";
    nikonLensHash["7F482D5024241C06"] = "Sigma 18-50mm F2.8 EX DC Macro";
    nikonLensHash["80481A1A24248506"] = "AF DX Fisheye-Nikkor 10.5mm f/2.8G ED";
    nikonLensHash["813476A638404B0E"] = "Sigma 150-600mm F5-6.3 DG OS HSM | S";
    nikonLensHash["815480801818860E"] = "AF-S Nikkor 200mm f/2G IF-ED VR";
    nikonLensHash["823476A638404B0E"] = "Sigma 150-600mm F5-6.3 DG OS HSM | C";
    nikonLensHash["82488E8E2424870E"] = "AF-S VR Nikkor 300mm f/2.8G IF-ED";
    nikonLensHash["8300B0B05A5A8804"] = "FSA-L2, EDG 65, 800mm F13 G";
    nikonLensHash["885450500C0C4B06"] = "Sigma 50mm F1.4 DG HSM | A";
    nikonLensHash["893C5380303C8B06"] = "AF-S DX Zoom-Nikkor 55-200mm f/4-5.6G ED";
    nikonLensHash["8A3C376A30304B0E"] = "Sigma 24-105mm F4 DG OS HSM";
    nikonLensHash["8A546A6A24248C0E"] = "AF-S VR Micro-Nikkor 105mm f/2.8G IF-ED";
    nikonLensHash["8B402D802C3C8D0E"] = "AF-S DX VR Zoom-Nikkor 18-200mm f/3.5-5.6G IF-ED";
    nikonLensHash["8B402D802C3CFD0E"] = "AF-S DX VR Zoom-Nikkor 18-200mm f/3.5-5.6G IF-ED [II]";
    nikonLensHash["8B4C2D4414144B06"] = "Sigma 18-35mm F1.8 DC HSM";
    nikonLensHash["8C402D532C3C8E06"] = "AF-S DX Zoom-Nikkor 18-55mm f/3.5-5.6G ED";
    nikonLensHash["8D445C8E343C8F0E"] = "AF-S VR Zoom-Nikkor 70-300mm f/4.5-5.6G IF-ED";
    nikonLensHash["8E3C2B5C24304B0E"] = "Sigma 17-70mm F2.8-4 DC Macro OS HSM | C";
    nikonLensHash["8F402D722C3C9106"] = "AF-S DX Zoom-Nikkor 18-135mm f/3.5-5.6G IF-ED";
    nikonLensHash["8F482B5024244B0E"] = "Sigma 17-50mm F2.8 EX DC OS HSM";
    nikonLensHash["903B5380303C920E"] = "AF-S DX VR Zoom-Nikkor 55-200mm f/4-5.6G IF-ED";
    nikonLensHash["90402D802C404B0E"] = "Sigma 18-200mm F3.5-6.3 II DC OS HSM";
    nikonLensHash["915444440C0C4B06"] = "Sigma 35mm f/1.4 DG HSM Art";
    nikonLensHash["922C2D882C404B0E"] = "Sigma 18-250mm F3.5-6.3 DC Macro OS HSM";
    nikonLensHash["92392D882C404B0E"] = "18-250mm F3.5-6.3 DC OS Macro HSM";
    nikonLensHash["9248243724249406"] = "AF-S Zoom-Nikkor 14-24mm f/2.8G ED";
    nikonLensHash["9348375C24249506"] = "AF-S Zoom-Nikkor 24-70mm f/2.8G ED";
    nikonLensHash["94402D532C3C9606"] = "AF-S DX Zoom-Nikkor 18-55mm f/3.5-5.6G ED II";
    nikonLensHash["94487C7C24244B0E"] = "Sigma 180mm F2.8 APO Macro EX DG OS";
    nikonLensHash["950037372C2C9706"] = "PC-E Nikkor 24mm f/3.5D ED";
    nikonLensHash["954C37372C2C9702"] = "PC-E Nikkor 24mm f/3.5D ED";
    nikonLensHash["96381F37343C4B06"] = "Sigma 12-24mm F4.5-5.6 II DG HSM";
    nikonLensHash["964898982424980E"] = "AF-S VR Nikkor 400mm f/2.8G ED";
    nikonLensHash["973CA0A03030990E"] = "AF-S VR Nikkor 500mm f/4G ED";
    nikonLensHash["97486A6A24244B0E"] = "Sigma Macro 105mm F2.8 EX DG OS HSM";
    nikonLensHash["983CA6A630309A00"] = "AF-S VR Nikkor 600mm f/4G ED VR";
    nikonLensHash["983CA6A630309A0E"] = "AF-S VR Nikkor 600mm f/4G ED";
    nikonLensHash["9848507624244B0E"] = "Sigma 50-150mm F2.8 EX APO DC OS HSM";
    nikonLensHash["994029622C3C9B0E"] = "AF-S DX VR Zoom-Nikkor 16-85mm f/3.5-5.6G ED";
    nikonLensHash["9948767624244B0E"] = "Sigma APO Macro 150mm F2.8 EX DG OS HSM";
    nikonLensHash["9A402D532C3C9C0E"] = "AF-S DX VR Zoom-Nikkor 18-55mm f/3.5-5.6G";
    nikonLensHash["9A4C505014149C06"] = "YN50mm F1.8N";
    nikonLensHash["9B004C4C24249D06"] = "PC-E Micro Nikkor 45mm f/2.8D ED";
    nikonLensHash["9B544C4C24249D02"] = "PC-E Micro Nikkor 45mm f/2.8D ED";
    nikonLensHash["9B5462620C0C4B06"] = "Sigma 85mm F1.4 EX DG HSM";
    nikonLensHash["9C485C8024244B0E"] = "Sigma 70-200mm F2.8 EX DG OS HSM";
    nikonLensHash["9C54565624249E06"] = "AF-S Micro Nikkor 60mm f/2.8G ED";
    nikonLensHash["9D00626224249F06"] = "PC-E Micro Nikkor 85mm f/2.8D";
    nikonLensHash["9D482B5024244B0E"] = "Sigma 17-50mm F2.8 EX DC OS HSM";
    nikonLensHash["9D54626224249F02"] = "PC-E Micro Nikkor 85mm f/2.8D";
    nikonLensHash["9E381129343C4B06"] = "Sigma 8-16mm F4.5-5.6 DC HSM";
    nikonLensHash["9E402D6A2C3CA00E"] = "AF-S DX VR Zoom-Nikkor 18-105mm f/3.5-5.6G ED";
    nikonLensHash["9F3750A034404B0E"] = "Sigma 50-500mm F4.5-6.3 DG OS HSM";
    nikonLensHash["9F5844441414A106"] = "AF-S DX Nikkor 35mm f/1.8G";
    nikonLensHash["A0402D532C3CCA0E"] = "AF-P DX Nikkor 18-55mm f/3.5-5.6G VR";
    nikonLensHash["A0402D532C3CCA8E"] = "AF-P DX Nikkor 18-55mm f/3.5-5.6G";
    nikonLensHash["A0402D742C3CBB0E"] = "AF-S DX Nikkor 18-140mm f/3.5-5.6G ED VR";
    nikonLensHash["A0482A5C24304B0E"] = "Sigma 17-70mm F2.8-4 DC Macro OS HSM";
    nikonLensHash["A05450500C0CA206"] = "50mm f/1.4G";
    nikonLensHash["A14018372C34A306"] = "AF-S DX Nikkor 10-24mm f/3.5-4.5G ED";
    nikonLensHash["A14119312C2C4B06"] = "Sigma 10-20mm F3.5 EX DC HSM";
    nikonLensHash["A15455550C0CBC06"] = "58mm f/1.4G";
    nikonLensHash["A2402D532C3CBD0E"] = "AF-S DX Nikkor 18-55mm f/3.5-5.6G VR II";
    nikonLensHash["A2485C802424A40E"] = "70-200mm f/2.8G ED VR II";
    nikonLensHash["A3385C8E3440CE0E"] = "AF-P DX Nikkor 70–300mm f/4.5–6.3G ED";
    nikonLensHash["A3385C8E3440CE8E"] = "AF-P DX Nikkor 70–300mm f/4.5–6.3G ED VR";
    nikonLensHash["A33C29443030A50E"] = "16-35mm f/4G ED VR";
    nikonLensHash["A33C5C8E303C4B0E"] = "Sigma 70-300mm F4-5.6 DG OS";
    nikonLensHash["A4402D8E2C40BF0E"] = "AF-S DX Nikkor 18-300mm f/3.5-6.3G ED VR";
    nikonLensHash["A4472D5024344B0E"] = "Sigma 18-50mm F2.8-4.5 DC OS HSM";
    nikonLensHash["A4485C802424CF0E"] = "70-200mm f/2.8E FL ED VR";
    nikonLensHash["A4485C802424CF4E"] = "AF-S Nikkor 70-200mm f/2.8E FL ED VR";
    nikonLensHash["A45437370C0CA606"] = "24mm f/1.4G ED";
    nikonLensHash["A5402D882C404B0E"] = "Sigma 18-250mm F3.5-6.3 DC OS HSM";
    nikonLensHash["A5403C8E2C3CA70E"] = "28-300mm f/3.5-5.6G ED VR";
    nikonLensHash["A54C44441414C006"] = "35mm f/1.8G ED";
    nikonLensHash["A5546A6A0C0CD006"] = "105mm f/1.4E ED";
    nikonLensHash["A5546A6A0C0CD046"] = "105mm f/1.4E ED";
    nikonLensHash["A6482F2F3030D106"] = "PC Nikkor 19mm f/4E ED";
    nikonLensHash["A6482F2F3030D146"] = "PC Nikkor 19mm f/4E ED";
    nikonLensHash["A648375C24244B06"] = "Sigma 24-70mm F2.8 IF EX DG HSM";
    nikonLensHash["A6488E8E2424A80E"] = "AF-S VR Nikkor 300mm f/2.8G IF-ED II";
    nikonLensHash["A64898982424C10E"] = "400mm f/2.8E FL ED VR";
    nikonLensHash["A73C5380303CC20E"] = "AF-S DX Nikkor 55-200mm f/4-5.6G ED VR II";
    nikonLensHash["A74011262C34D206"] = "AF-S Fisheye Nikkor 8-15mm f/3.5-4.5E ED";
    nikonLensHash["A74011262C34D246"] = "AF-S Fisheye Nikkor 8-15mm f/3.5-4.5E ED";
    nikonLensHash["A74980A024244B06"] = "Sigma APO 200-500mm F2.8 EX DG";
    nikonLensHash["A74B62622C2CA90E"] = "AF-S DX Micro Nikkor 85mm f/3.5G ED VR";
    nikonLensHash["A8381830343CD30E"] = "AF-P DX Nikkor 10–20mm f/4.5–5.6G VR";
    nikonLensHash["A8381830343CD38E"] = "AF-P DX Nikkor 10-20mm f/4.5-5.6G VR";
    nikonLensHash["A84880983030AA0E"] = "AF-S VR Zoom-Nikkor 200-400mm f/4G IF-ED II";
    nikonLensHash["A8488E8E3030C30E"] = "300mm f/4E PF ED VR";
    nikonLensHash["A8488E8E3030C34E"] = "300mm f/4E PF ED VR";
    nikonLensHash["A94C31311414C406"] = "20mm f/1.8G ED";
    nikonLensHash["A95480801818AB0E"] = "200mm f/2G ED VR II";
    nikonLensHash["AA3C376E3030AC0E"] = "24-120mm f/4G ED VR";
    nikonLensHash["AA48375C2424C50E"] = "AF-S Nikkor 24-70mm f/2.8E ED VR";
    nikonLensHash["AA48375C2424C54E"] = "24-70mm f/2.8E ED VR";
    nikonLensHash["AB3CA0A03030C64E"] = "500mm f/4E FL ED VR";
    nikonLensHash["AB445C8E343CD60E"] = "AF-P Nikkor 70-300mm f/4.5–5.6E ED VR";
    nikonLensHash["AB445C8E343CD6CE"] = "AF-P Nikkor 70-300mm f/4.5–5.6E ED VR";
    nikonLensHash["AC38538E343CAE0E"] = "AF-S DX VR Nikkor 55-300mm f/4.5-5.6G ED";
    nikonLensHash["AC3CA6A63030C74E"] = "600mm f/4E FL ED VR";
    nikonLensHash["AC543C3C0C0CD706"] = "AF-S Nikkor 28mm f/1.4E ED";
    nikonLensHash["AC543C3C0C0CD746"] = "AF-S Nikkor 28mm f/1.4E ED";
    nikonLensHash["AD3C2D8E2C3CAF0E"] = "AF-S DX Nikkor 18-300mm f/3.5-5.6G ED VR";
    nikonLensHash["AD4828602430C80E"] = "AF-S DX Nikkor 16-80mm f/2.8-4E ED VR";
    nikonLensHash["AD4828602430C84E"] = "AF-S DX Nikkor 16-80mm f/2.8-4E ED VR";
    nikonLensHash["AE3C80A03C3CC90E"] = "200-500mm f/5.6E ED VR";
    nikonLensHash["AE3C80A03C3CC94E"] = "200-500mm f/5.6E ED VR";
    nikonLensHash["AE5462620C0CB006"] = "85mm f/1.4G";
    nikonLensHash["AF4C37371414CC06"] = "24mm f/1.8G ED";
    nikonLensHash["AF5444440C0CB106"] = "35mm f/1.4G";
    nikonLensHash["B04C50501414B206"] = "50mm f/1.8G";
    nikonLensHash["B14848482424B306"] = "AF-S DX Micro Nikkor 40mm f/2.8G";
    nikonLensHash["B2485C803030B40E"] = "70-200mm f/4G ED VR";
    nikonLensHash["B34C62621414B506"] = "85mm f/1.8G";
    nikonLensHash["B44037622C34B60E"] = "AF-S VR Zoom-Nikkor 24-85mm f/3.5-4.5G IF-ED";
    nikonLensHash["B54C3C3C1414B706"] = "28mm f/1.8G";
    nikonLensHash["B63CB0B03C3CB80E"] = "AF-S VR Nikkor 800mm f/5.6E FL ED";
    nikonLensHash["B63CB0B03C3CB84E"] = "AF-S VR Nikkor 800mm f/5.6E FL ED";
    nikonLensHash["B648375624241C02"] = "Sigma 24-60mm F2.8 EX DG";
    nikonLensHash["B7446098343CB90E"] = "80-400mm f/4.5-5.6G ED VR";
    nikonLensHash["B8402D442C34BA06"] = "18-35mm f/3.5-4.5G ED";
    nikonLensHash["BF3C1B1B30300104"] = "Irix 11mm f/4 Firefly";
    nikonLensHash["BF4E26261E1E0104"] = "Irix 15mm f/2.4 Firefly";
    nikonLensHash["C334689838404B4E"] = "Sigma 100-400mm F5-6.3 DG OS HSM | C";
    nikonLensHash["CC4C506814144B06"] = "Sigma 50-100mm F1.8 DC HSM | A";
    nikonLensHash["CD3D2D702E3C4B0E"] = "Sigma 18-125mm F3.8-5.6 DC OS HSM";
    nikonLensHash["CE3476A038404B0E"] = "Sigma 150-500mm F5-6.3 DG OS APO HSM";
    nikonLensHash["CF386E98343C4B0E"] = "Sigma APO 120-400mm F4.5-5.6 DG OS HSM";
    nikonLensHash["DC48191924244B06"] = "Sigma 10mm F2.8 EX DC HSM Fisheye";
    nikonLensHash["DE5450500C0C4B06"] = "Sigma 50mm F1.4 EX DG HSM";
    nikonLensHash["E03C5C8E303C4B06"] = "Sigma 70-300mm F4-5.6 APO DG Macro HSM";
    nikonLensHash["E0402D982C41DF4E"] = "AF 18-400mm F/3.5-6.3 Di II VC HLD (B028)";
    nikonLensHash["E158373714141C02"] = "Sigma 24mm F1.8 EX DG Aspherical Macro";
    nikonLensHash["E34076A63840DF4E"] = "Tamron SP 150-600mm f/5-6.3 Di VC USD G2";
    nikonLensHash["E354505024243502"] = "Sigma Macro 50mm F2.8 EX DG";
    nikonLensHash["E45464642424DF0E"] = "Tamron SP 90mm f/2.8 Di VC USD Macro 1:1 (F017)";
    nikonLensHash["E5546A6A24243502"] = "Sigma Macro 105mm F2.8 EX DG";
    nikonLensHash["E6402D802C40DF0E"] = "Tamron AF 18-200mm f/3.5-6.3 Di II VC (B018)";
    nikonLensHash["E6413C8E2C401C02"] = "Sigma 28-300mm F3.5-6.3 DG Macro";
    nikonLensHash["E74C4C4C1414DF0E"] = "Tamron SP 45mm f/1.8 Di VC USD (F013)";
    nikonLensHash["E84C44441414DF0E"] = "Tamron SP 35mm f/1.8 Di VC USD (F012)";
    nikonLensHash["E948273E2424DF0E"] = "Tamron SP 15-30mm f/2.8 Di VC USD (A012)";
    nikonLensHash["E954375C24241C02"] = "Sigma 24-70mm F2.8 EX DG Macro";
    nikonLensHash["EA40298E2C40DF0E"] = "Tamron AF 16-300mm f/3.5-6.3 Di II VC PZD (B016)";
    nikonLensHash["EA48272724241C02"] = "Sigma 15mm F2.8 EX Diagonal Fisheye";
    nikonLensHash["EB4076A63840DF0E"] = "Tamron SP AF 150-600mm f/5-6.3 VC USD (A011)";
    nikonLensHash["ED402D802C404B0E"] = "Sigma 18-200mm F3.5-6.3 DC OS HSM";
    nikonLensHash["EE485C8024244B06"] = "Sigma 70-200mm F2.8 EX APO DG Macro HSM II";
    nikonLensHash["F0381F37343C4B06"] = "Sigma 12-24mm F4.5-5.6 EX DG Aspherical HSM";
    nikonLensHash["F03F2D8A2C40DF0E"] = "Tamron AF 18-270mm f/3.5-6.3 Di II VC PZD (B008)";
    nikonLensHash["F144A0A034344B02"] = "Sigma APO 500mm F4.5 EX DG HSM";
    nikonLensHash["F1475C8E303CDF0E"] = "Tamron SP 70-300mm f/4-5.6 Di VC USD (A005)";
    nikonLensHash["F348688E30304B02"] = "Sigma APO 100-300mm F4 EX IF HSM";
    nikonLensHash["F3542B502424840E"] = "Tamron SP AF 17-50mm f/2.8 XR Di II VC LD Aspherical (IF) (B005)";
    nikonLensHash["F454565618188406"] = "Tamron SP AF 60mm f/2.0 Di II Macro 1:1 (G005)";
    nikonLensHash["F5402C8A2C40400E"] = "Tamron AF 18-270mm f/3.5-6.3 Di II VC LD Aspherical (IF) Macro (B003)";
    nikonLensHash["F548767624244B06"] = "Sigma APO Macro 150mm F2.8 EX DG HSM";
    nikonLensHash["F63F18372C348406"] = "Tamron SP AF 10-24mm f/3.5-4.5 Di II LD Aspherical (IF) (B001)";
    nikonLensHash["F63F18372C34DF06"] = "Tamron SP AF 10-24mm f/3.5-4.5 Di II LD Aspherical (IF) (B001)";
    nikonLensHash["F6482D5024244B06"] = "Sigma 18-50mm F2.8 EX DC Macro";
    nikonLensHash["F7535C8024244006"] = "Tamron SP AF 70-200mm f/2.8 Di LD (IF) Macro (A001)";
    nikonLensHash["F7535C8024248406"] = "Tamron SP AF 70-200mm f/2.8 Di LD (IF) Macro (A001)";
    nikonLensHash["F8543E3E0C0C4B06"] = "Sigma 30mm F1.4 EX DC HSM";
    nikonLensHash["F85464642424DF06"] = "Tamron SP AF 90mm f/2.8 Di Macro 1:1 (272NII)";
    nikonLensHash["F855646424248406"] = "Tamron SP AF 90mm f/2.8 Di Macro 1:1 (272NII)";
    nikonLensHash["F93C1931303C4B06"] = "Sigma 10-20mm F4-5.6 EX DC HSM";
    nikonLensHash["F9403C8E2C40400E"] = "Tamron AF 28-300mm f/3.5-6.3 XR Di VC LD Aspherical (IF) Macro (A20)";
    nikonLensHash["FA543C5E24248406"] = "Tamron SP AF 28-75mm f/2.8 XR Di LD Aspherical (IF) Macro (A09NII)";
    nikonLensHash["FA543C5E2424DF06"] = "Tamron SP AF 28-75mm f/2.8 XR Di LD Aspherical (IF) Macro (A09NII)";
    nikonLensHash["FA546E8E24244B02"] = "Sigma APO 120-300mm F2.8 EX DG HSM";
    nikonLensHash["FB542B5024248406"] = "Tamron SP AF 17-50mm f/2.8 XR Di II LD Aspherical (IF) (A16NII)";
    nikonLensHash["FB548E8E24244B02"] = "Sigma APO 300mm F2.8 EX DG HSM";
    nikonLensHash["FC402D802C40DF06"] = "Tamron AF 18-200mm f/3.5-6.3 XR Di II LD Aspherical (IF) Macro (A14NII)";
    nikonLensHash["FD47507624244B06"] = "Sigma 50-150mm F2.8 EX APO DC HSM II";
    nikonLensHash["FE47000024244B06"] = "Sigma 4.5mm F2.8 EX DC HSM Circular Fisheye";
    nikonLensHash["FE48375C2424DF0E"] = "Tamron SP 24-70mm f/2.8 Di VC USD (A007)";
    nikonLensHash["FE535C8024248406"] = "Tamron SP AF 70-200mm f/2.8 Di LD (IF) Macro (A001)";
    nikonLensHash["FE545C802424DF0E"] = "Tamron SP 70-200mm f/2.8 Di VC USD (A009)";
    nikonLensHash["FE5464642424DF0E"] = "Tamron SP 90mm f/2.8 Di VC USD Macro 1:1 (F004)";
    nikonLensHash["FF402D802C404B06"] = "Sigma 18-200mm F3.5-6.3 DC";
}

QByteArray Nikon::nikonDecrypt(QByteArray bData, uint32_t count, uint32_t serial)
{
    quint8 xlat[2][256] = {
       { 0xc1,0xbf,0x6d,0x0d,0x59,0xc5,0x13,0x9d,0x83,0x61,0x6b,0x4f,0xc7,0x7f,0x3d,0x3d,
         0x53,0x59,0xe3,0xc7,0xe9,0x2f,0x95,0xa7,0x95,0x1f,0xdf,0x7f,0x2b,0x29,0xc7,0x0d,
         0xdf,0x07,0xef,0x71,0x89,0x3d,0x13,0x3d,0x3b,0x13,0xfb,0x0d,0x89,0xc1,0x65,0x1f,
         0xb3,0x0d,0x6b,0x29,0xe3,0xfb,0xef,0xa3,0x6b,0x47,0x7f,0x95,0x35,0xa7,0x47,0x4f,
         0xc7,0xf1,0x59,0x95,0x35,0x11,0x29,0x61,0xf1,0x3d,0xb3,0x2b,0x0d,0x43,0x89,0xc1,
         0x9d,0x9d,0x89,0x65,0xf1,0xe9,0xdf,0xbf,0x3d,0x7f,0x53,0x97,0xe5,0xe9,0x95,0x17,
         0x1d,0x3d,0x8b,0xfb,0xc7,0xe3,0x67,0xa7,0x07,0xf1,0x71,0xa7,0x53,0xb5,0x29,0x89,
         0xe5,0x2b,0xa7,0x17,0x29,0xe9,0x4f,0xc5,0x65,0x6d,0x6b,0xef,0x0d,0x89,0x49,0x2f,
         0xb3,0x43,0x53,0x65,0x1d,0x49,0xa3,0x13,0x89,0x59,0xef,0x6b,0xef,0x65,0x1d,0x0b,
         0x59,0x13,0xe3,0x4f,0x9d,0xb3,0x29,0x43,0x2b,0x07,0x1d,0x95,0x59,0x59,0x47,0xfb,
         0xe5,0xe9,0x61,0x47,0x2f,0x35,0x7f,0x17,0x7f,0xef,0x7f,0x95,0x95,0x71,0xd3,0xa3,
         0x0b,0x71,0xa3,0xad,0x0b,0x3b,0xb5,0xfb,0xa3,0xbf,0x4f,0x83,0x1d,0xad,0xe9,0x2f,
         0x71,0x65,0xa3,0xe5,0x07,0x35,0x3d,0x0d,0xb5,0xe9,0xe5,0x47,0x3b,0x9d,0xef,0x35,
         0xa3,0xbf,0xb3,0xdf,0x53,0xd3,0x97,0x53,0x49,0x71,0x07,0x35,0x61,0x71,0x2f,0x43,
         0x2f,0x11,0xdf,0x17,0x97,0xfb,0x95,0x3b,0x7f,0x6b,0xd3,0x25,0xbf,0xad,0xc7,0xc5,
         0xc5,0xb5,0x8b,0xef,0x2f,0xd3,0x07,0x6b,0x25,0x49,0x95,0x25,0x49,0x6d,0x71,0xc7 },
       { 0xa7,0xbc,0xc9,0xad,0x91,0xdf,0x85,0xe5,0xd4,0x78,0xd5,0x17,0x46,0x7c,0x29,0x4c,
         0x4d,0x03,0xe9,0x25,0x68,0x11,0x86,0xb3,0xbd,0xf7,0x6f,0x61,0x22,0xa2,0x26,0x34,
         0x2a,0xbe,0x1e,0x46,0x14,0x68,0x9d,0x44,0x18,0xc2,0x40,0xf4,0x7e,0x5f,0x1b,0xad,
         0x0b,0x94,0xb6,0x67,0xb4,0x0b,0xe1,0xea,0x95,0x9c,0x66,0xdc,0xe7,0x5d,0x6c,0x05,
         0xda,0xd5,0xdf,0x7a,0xef,0xf6,0xdb,0x1f,0x82,0x4c,0xc0,0x68,0x47,0xa1,0xbd,0xee,
         0x39,0x50,0x56,0x4a,0xdd,0xdf,0xa5,0xf8,0xc6,0xda,0xca,0x90,0xca,0x01,0x42,0x9d,
         0x8b,0x0c,0x73,0x43,0x75,0x05,0x94,0xde,0x24,0xb3,0x80,0x34,0xe5,0x2c,0xdc,0x9b,
         0x3f,0xca,0x33,0x45,0xd0,0xdb,0x5f,0xf5,0x52,0xc3,0x21,0xda,0xe2,0x22,0x72,0x6b,
         0x3e,0xd0,0x5b,0xa8,0x87,0x8c,0x06,0x5d,0x0f,0xdd,0x09,0x19,0x93,0xd0,0xb9,0xfc,
         0x8b,0x0f,0x84,0x60,0x33,0x1c,0x9b,0x45,0xf1,0xf0,0xa3,0x94,0x3a,0x12,0x77,0x33,
         0x4d,0x44,0x78,0x28,0x3c,0x9e,0xfd,0x65,0x57,0x16,0x94,0x6b,0xfb,0x59,0xd0,0xc8,
         0x22,0x36,0xdb,0xd2,0x63,0x98,0x43,0xa1,0x04,0x87,0x86,0xf7,0xa6,0x26,0xbb,0xd6,
         0x59,0x4d,0xbf,0x6a,0x2e,0xaa,0x2b,0xef,0xe6,0x78,0xb6,0x4e,0xe0,0x2f,0xdc,0x7c,
         0xbe,0x57,0x19,0x32,0x7e,0x2a,0xd0,0xb8,0xba,0x29,0x00,0x3c,0x52,0x7d,0xa8,0x49,
         0x3b,0x2d,0xeb,0x25,0x49,0xfa,0xa3,0xaa,0x39,0xa7,0xc5,0xa7,0x50,0x11,0x36,0xfb,
         0xc6,0x67,0x4a,0xf5,0xa5,0x12,0x65,0x7e,0xb0,0xdf,0xaf,0x4e,0xb3,0x61,0x7f,0x2f }
   };

   quint8 key = 0;
   for (int i = 0; i < 4; ++i) {
       key ^= (count >> (i*8)) & 0xff;
   }
   quint8 ci = xlat[0][serial & 0xff];
   quint8 cj = xlat[1][key];
   quint8 ck = 0x60;
   // 1st 4 bytes not encrypted
   for (int i = 4; i < bData.size(); ++i) {
       cj += ci * ck++;
       quint8 x = static_cast<quint8>(bData[i]);
       x ^= cj;
       bData[i] = static_cast<char>(x);
   }
   return bData;
}

bool Nikon::parse(MetadataParameters &p,
                  ImageMetadata &m,
                  IFD *ifd,
                  Exif *exif,
                  Jpeg *jpeg,
                  GPS *gps)
{
    if (G::isLogger) G::log("Nikon::parse");
    // moved file.open to readMetadata
    p.file.seek(0);

    // get endian
    bool isBigEnd;
    quint32 order = u.get16(p.file.read(2));
    if (order == 0x4949 || order == 0x4D4D) {
        order == 0x4D4D ? isBigEnd = true : isBigEnd = false;
    }
    else {
        QString msg = "Endian order not found.";
        G::issue("Error", msg, "Nikon::parse", m.row, m.fPath);
        return false;
    }
    p.file.read(2);       // skip over 0x2A
    // get offset to first IFD and read it
    quint32 offsetIfd0 = u.get32(p.file.read(4), isBigEnd);
    // Nikon does not chain IFDs
    p.hdr = "IFD0";
    p.offset = offsetIfd0;
    p.hash = &exif->hash;
    ifd->readIFD(p, isBigEnd);

    // IFD0 Offsets
    quint32 offsetEXIF = 0;
    offsetEXIF = ifd->ifdDataHash.value(34665).tagValue;

    quint32 offsetGPS = 0;
    if (ifd->ifdDataHash.contains(34853))
        offsetGPS = ifd->ifdDataHash.value(34853).tagValue;

    m.xmpSegmentOffset = ifd->ifdDataHash.value(700).tagValue;
    m.xmpSegmentLength = ifd->ifdDataHash.value(700).tagCount /*+ m.xmpSegmentOffset*/;
    if (m.xmpSegmentOffset) m.isXmp = true;
    else m.isXmp = false;

    // pull data reqd from IFD0
    m.make = u.getString(p.file, ifd->ifdDataHash.value(271).tagValue, ifd->ifdDataHash.value(271).tagCount);
    m.model = u.getString(p.file, ifd->ifdDataHash.value(272).tagValue, ifd->ifdDataHash.value(272).tagCount);
    m.orientation = static_cast<int>(ifd->ifdDataHash.value(274).tagValue);
    m.creator = u.getString(p.file, ifd->ifdDataHash.value(315).tagValue, ifd->ifdDataHash.value(315).tagCount);

//    reportMetadata();

    /* Nikon provides an offset in IFD0 to the offsets for all the subIFDs
    in subIFD0.  Models including the D2H and before have a different structure
    with only one subIFD and an additional preview IFD identified in maker
    notes */
    QList<quint32> ifdOffsets;
    if(ifd->ifdDataHash.contains(330)) {
        if (ifd->ifdDataHash.value(330).tagCount > 1)
            ifdOffsets = ifd->getSubIfdOffsets(p.file, ifd->ifdDataHash.value(330).tagValue,
                             static_cast<int>(ifd->ifdDataHash.value(330).tagCount), isBigEnd);
        else ifdOffsets.append(ifd->ifdDataHash.value(330).tagValue);

        QString hdr;
        // SubIFD1 contains full size jpg offset and length
        if (ifdOffsets.count() > 0) {
            p.hdr = "SubIFD1";
            p.offset = ifdOffsets[0];
            ifd->readIFD(p, isBigEnd);
            // pull data reqd from SubIFD1
            if (ifd->ifdDataHash.contains(513)) {
                // newer models
                m.offsetFull = ifd->ifdDataHash.value(513).tagValue;
                m.lengthFull = ifd->ifdDataHash.value(514).tagValue;
                p.offset = m.offsetFull;
                jpeg->getWidthHeight(p, m.widthOrigPreview, m.heightOrigPreview);
            }
            else {
            // D2H and older
                m.width = ifd->ifdDataHash.value(256).tagValue;
                m.height = ifd->ifdDataHash.value(257).tagValue;
                m.widthOrigPreview = m.width;
                m.heightOrigPreview = m.height;
            }
        }

        // pull data reqd from SubIFD2
        // SubIFD2 contains image width and height

        if (ifdOffsets.count() > 1) {
            p.hdr = "SubIFD2";
            p.offset = ifdOffsets[1];
            ifd->readIFD(p, isBigEnd);
            m.width = ifd->ifdDataHash.value(256).tagValue;
            m.height = ifd->ifdDataHash.value(257).tagValue;
        }

        /*
        if (m.orientation == 6 || m.orientation == 8) {
           int swap = m.width;
           m.width = m.height;
           m.height = swap;
        }

        SubIFD3 contains small size jpg offset and length
        if (ifdOffsets.count() > 2) {
           hdr = "SubIFD3";
           p.hdr = "SubIFD3";
           p.offset = ifdOffsets[2];
           ifd->readIFD(p, isBigEnd);
           m.offsetSmall = ifd->ifdDataHash.value(513).tagValue;
           m.lengthSmall = ifd->ifdDataHash.value(514).tagValue;
           // if (lengthSmallJPG) verifyEmbeddedJpg(offsetSmallJPG, lengthSmallJPG);
        }
        //*/
    }

    // read ExifIFD
    p.hdr = "IFD Exif";
    p.offset = offsetEXIF;
    ifd->readIFD(p, isBigEnd);

    // EXIF: created datetime
    QString createdExif;
    createdExif = u.getString(p.file, ifd->ifdDataHash.value(36868).tagValue,
                        ifd->ifdDataHash.value(36868).tagCount).left(19);
    if (createdExif.length() > 0) m.createdDate = QDateTime::fromString(createdExif, "yyyy:MM:dd hh:mm:ss");

    // Exif: get shutter speed
    if (ifd->ifdDataHash.contains(33434)) {
        double x = u.getReal(p.file,
                                      ifd->ifdDataHash.value(33434).tagValue,
                                      isBigEnd);
        /* 0, negative or NaN: 1/x would store "1/-2147483648 sec" */
        if (!(x > 0)) {
            G::issueDedup("Info", "Exposure time is zero or unreadable, left blank",
                          "Nikon::parse", -1, p.fPath);
        }
        else if (x < 1) {
            int t = qRound(1/x);
            m.exposureTime = "1/" + QString::number(t);
            m.exposureTimeNum = x;
        } else {
            int t = static_cast<int>(x);
            m.exposureTime = QString::number(t);
            m.exposureTimeNum = t;
        }
        m.exposureTime += " sec";
    } else {
        m.exposureTime = "";
    }
    // Exif: aperture
    if (ifd->ifdDataHash.contains(33437)) {
        double x = u.getReal(p.file,
                                      ifd->ifdDataHash.value(33437).tagValue,
                                      isBigEnd);
        m.aperture = "f/" + QString::number(x, 'f', 1);
        m.apertureNum = (qRound(x * 10) / 10.0);
    } else {
        m.aperture = "";
        m.apertureNum = 0;
    }
    // Exif: ISO
    if (ifd->ifdDataHash.contains(34855)) {
        quint32 x = ifd->ifdDataHash.value(34855).tagValue;
        m.ISONum = static_cast<int>(x);
        m.ISO = QString::number(m.ISONum);
    } else {
        m.ISO = "";
        m.ISONum = 0;
    }
    // EXIF: Exposure compensation
    if (ifd->ifdDataHash.contains(37380)) {
        // tagType = 10 signed rational
        double x = u.getReal_s(p.file,
                                      ifd->ifdDataHash.value(37380).tagValue,
                                      isBigEnd);
        m.exposureCompensation = QString::number(x, 'f', 1) + " EV";
        m.exposureCompensationNum = x;
    } else {
        m.exposureCompensation = "";
        m.exposureCompensationNum = 0;
    }
    // Exif: focal length
    if (ifd->ifdDataHash.contains(37386)) {
        double x = u.getReal(p.file,
                                      ifd->ifdDataHash.value(37386).tagValue,
                                      isBigEnd);
        m.focalLengthNum = static_cast<int>(x);
        m.focalLength = QString::number(x, 'f', 0) + "mm";
    } else {
        m.focalLength = "";
        m.focalLengthNum = 0;
    }
    // Exif: lens model (try here first for Z lenses, then maker, then exiftool)
    m.lens = u.getString(p.file, ifd->ifdDataHash.value(42036).tagValue, ifd->ifdDataHash.value(42036).tagCount);

    // Exif: read makernoteIFD
    quint32 makerOffset = ifd->ifdDataHash.value(37500).tagValue;
    if (ifd->ifdDataHash.contains(37500)) {

        /* The makerOffsetBase starts 10 or 12 bits after the offset at endian
        4949 for all recent Nikons. Earlier Nikons, D2H and before, use an endian
        4D4D.  All offsets in the makernoteIFD are relative to makerOffsetBase.
        */

        quint32 endian;
        bool foundEndian = false;
        p.file.seek(makerOffset);
        int step = 0;
        while (!foundEndian) {
            quint32 order = u.get16(p.file.read(2));
            if (order == 0x4949 || order == 0x4D4D) {
                order == 0x4D4D ? isBigEnd = true : isBigEnd = false;
                // offsets are from the endian position in JPEGs
                // therefore must adjust all offsets found in tagValue
                foundEndian = true;
            }
            // add condition to check for EOF
            step++;
            if (step > 100) {
                QString msg = "Endian order not found.";
                G::issue("Error", msg, "Nikon::parse", m.row, m.fPath);
                break;
            }
        }
        quint32 makerOffsetBase = static_cast<quint32>(p.file.pos()) - 2;

        if (p.report) {
            p.rpt << "\nMaker Offset = "
                << makerOffset
                << " / " << QString::number(makerOffset, 16)
                << "  Maker offset base = "
                << makerOffsetBase
                << " / " << QString::number(makerOffsetBase, 16);
        }


        makerOffset = makerOffsetBase + 8;
        p.hdr = "IFD Nikon Maker Note";
        p.offset = makerOffset;
        p.hash = &nikonMakerHash;
        ifd->readIFD(p, isBigEnd);

        // Get serial number, shutter count and lens type to decrypt the lens info
        m.cameraSN = u.getString(p.file, ifd->ifdDataHash.value(29).tagValue + makerOffsetBase,
                                       ifd->ifdDataHash.value(29).tagCount);
        m.shutterCount = ifd->ifdDataHash.value(167).tagValue;
        /* The camera's color space SETTING, MakerNote 0x001E (1 = sRGB, 2 = Adobe RGB,
           the EXIF codes). Nikon writes no EXIF ColorSpace, so without this every NEF
           was blank; it is what the embedded previews were encoded in. An embedded
           profile, if one turns up, still decides (Metadata/colorspaces.h). */
        if (ifd->ifdDataHash.contains(0x001E))
            m.colorSpace = ColorSpaces::fromExif(int(ifd->ifdDataHash.value(0x001E).tagValue));
        uint lensType = 0;
        lensType = ifd->ifdDataHash.value(131).tagValue;

        /*  THE LENS ID IS 7 BYTES OF LensData (tag 0x98) PLUS LensType, and where those
            7 bytes sit -- and whether they are encrypted -- depends on the LensData
            VERSION in its first 4 bytes (exiftool Nikon.pm, tag 0x0098):

                0100        D100, D1X     plain      offset 0x06
                0101        D70, D70s     plain      offset 0x0b
                0201-0203   D2X, D700...  encrypted  offset 0x0b
                0204        D90, D850...  encrypted  offset 0x0c
                0800-0802   Z6, Z7, Z9    encrypted  offset 0x0d

            This always decrypted and always read offset 0x0c, so only 0204 bodies ever
            matched nikonLensHash. Every other NEF then fell through to an exiftool
            PROCESS LAUNCH on every metadata read -- and asked it for LensModel, which
            these bodies do not write, so it returned nothing and the next read of the
            same file launched it again. Twenty reader threads doing that made a fork
            storm: fork() takes every malloc zone lock and the objc runtime locks, and
            the GUI thread sampled 97% blocked in __ulock_wait2 behind them (multi-second
            GUI STALLs in a 148k-row catalog). Validated against exiftool's LensID on 40
            NEFs spanning 0100/0201/0203/0204/0801: all keys match.

            The serial key follows exiftool's SerialKey: a numeric serial is its own
            key, otherwise 0x22 for a D50 and 0x60 for everything else. toInt() gave 0.

            An unknown lens stays blank. No exiftool fallback: it is a process launch
            inside a parser that runs for every thumbnail. */
        const QString sn = m.cameraSN.trimmed();
        bool snIsNumber = false;
        uint32_t serial = sn.toUInt(&snIsNumber);
        if (!snIsNumber) serial = m.model.trimmed().endsWith("D50") ? 0x22 : 0x60;
        uint32_t count = static_cast<uint32_t>(m.shutterCount);
        quint32 offset = ifd->ifdDataHash.value(152).tagValue + makerOffsetBase;
        QByteArray lensData = u.getByteArray(p.file, offset,
                                             ifd->ifdDataHash.value(152).tagCount);
        const QByteArray version = lensData.left(4);
        int idOffset = -1;
        bool encrypted = true;
        if (version == "0100") { idOffset = 0x06; encrypted = false; }
        else if (version == "0101") { idOffset = 0x0b; encrypted = false; }
        else if (version >= "0201" && version <= "0203") idOffset = 0x0b;
        else if (version == "0204") idOffset = 0x0c;
        else if (version >= "0800" && version <= "0802") idOffset = 0x0d;
        m.nikonLensCode = "";
        if (idOffset >= 0 && lensData.size() >= idOffset + 7) {
            if (encrypted) lensData = nikonDecrypt(lensData, count, serial);
            QByteArray lensId = lensData.mid(idOffset, 7);
            lensId.append(static_cast<char>(lensType));
            m.nikonLensCode = lensId.toHex().toUpper();
        }
        if (m.lens.isEmpty() && !m.nikonLensCode.isEmpty())
            m.lens = nikonLensHash.value(m.nikonLensCode);
        /*
        or could go with nikonLensHash<QString, QString>
        and use lensInfo.toHex().toUpper() as the key  */

        /* NIKON CAPTURE'S ROTATION (Metadata/previewturn.h): the previews were
           re-rendered turned and EXIF Orientation left alone, so the turn becomes
           part of the orientation and is remembered as previewTurn. */
        m.previewTurn = 0;
        if (ifd->ifdDataHash.contains(0x0e01)) {
            const IFDData nc = ifd->ifdDataHash.value(0x0e01);
            if (nc.tagCount > 22 && nc.tagCount < 1000000) {
                const QByteArray ncData =
                    u.getByteArray(p.file, nc.tagValue + makerOffsetBase, nc.tagCount);
                const int turn = PreviewTurn::nikonCaptureRotation(ncData);
                if (turn && PreviewTurn::degreesOf(m.orientation) >= 0) {
                    m.previewTurn = turn;
                    m.orientation = PreviewTurn::turned(m.orientation == 0 ? 1
                                                        : m.orientation, turn);
                }
            }
        }

        // Find the preview IFD offset
        if (ifd->ifdDataHash.contains(17)) {
            p.hdr = "IFD Nikon Maker Note: PreviewIFD";
            quint32 offset = ifd->ifdDataHash.value(17).tagValue + makerOffsetBase;
            p.offset = offset;
            p.hash = &exif->hash;
            ifd->readIFD(p, isBigEnd);

            m.offsetThumb = ifd->ifdDataHash.value(513).tagValue + makerOffsetBase;
            m.lengthThumb = ifd->ifdDataHash.value(514).tagValue;
            // older nikons like D2h and D100
            if (m.lengthFull == 0 && m.lengthThumb > 0) {
                m.offsetFull = m.offsetThumb;
                m.lengthFull = m.lengthThumb;
                p.offset = m.offsetFull;
                /* The preview's REAL size. The SubIFD1 branch above set it to the
                   sensor's (2496x1648 on a D2H) for want of anything better, so the
                   Metadata panel's "Preview dim" claimed a full-size preview for a
                   570x375 JPEG (2026-11-27). */
                jpeg->getWidthHeight(p, m.widthOrigPreview, m.heightOrigPreview);
            }
//            if (lengthSmallJPG) verifyEmbeddedJpg(offsetSmallJPG, lengthSmallJPG);
        }
    }

    // jpg preview metadata report information
    if (p.report) {
        p.offset = m.offsetFull;
        Jpeg jpeg;
        IPTC iptc;
        GPS gps;
        jpeg.parse(p, m, ifd, &iptc, exif, &gps);
    }

    // read GPSIFD
    if (offsetGPS) {
        p.file.seek(offsetGPS);
        p.hdr = "IFD GPS";
        p.hash = &gps->hash;
        p.offset = offsetGPS;
        ifd->readIFD(p, isBigEnd);

        if (ifd->ifdDataHash.contains(1)) {  // 1 = GPSLatitudeRef
            // process GPS info
            QString gpsCoord = gps->decode(p.file, ifd->ifdDataHash, isBigEnd);
            m.gpsCoord = gpsCoord;
        }
    }

    // read XMP
    bool okToReadXmp = true;
    if (m.isXmp && okToReadXmp && !G::stop) {
        Xmp xmp(p.file, m.xmpSegmentOffset, m.xmpSegmentLength, p.instance);
        applyXmp(xmp, m, p);

        if (p.report) p.xmpString = xmp.docToQString();
//        if (p.report) p.xmpString = xmp.xmpAsString();
    }

    return true;
}

/* ------------------------------------------------------------------------------------------
   NikonRaw::UnpackCfa  --  Nikon NEF compressed sensor unpack (Huffman + curve + predictors)
   Ported from dcraw's nikon_load_raw; validated byte-identical to libraw on 12/14-bit lossless.
   ------------------------------------------------------------------------------------------ */

namespace {

/* dcraw's Nikon Huffman trees: 16 code-length counts followed by the leaf symbols (low nibble =
   bit length, high nibble = shift for the lossy trees). Index by version/bit-depth. */
const quint8 kNikonTree[6][32] = {
 {0,1,5,1,1,1,1,1,1,2,0,0,0,0,0,0, 5,4,3,6,2,7,1,0,8,9,11,10,12,0,0,0},
 {0,1,5,1,1,1,1,1,1,2,0,0,0,0,0,0, 0x39,0x5a,0x38,0x27,0x16,5,4,3,2,1,0,11,12,12,0,0},
 {0,1,4,2,3,1,2,0,0,0,0,0,0,0,0,0, 5,4,6,3,7,2,8,1,9,0,10,11,12,0,0,0},
 {0,1,4,3,1,1,1,1,1,2,0,0,0,0,0,0, 5,6,4,7,8,3,9,2,1,0,10,11,12,13,14,0},
 {0,1,5,1,1,1,1,1,1,1,2,0,0,0,0,0, 8,0x5c,0x4b,0x3a,0x29,7,6,5,4,3,2,1,0,13,14,0},
 {0,1,4,2,2,3,1,2,0,0,0,0,0,0,0,0, 7,6,8,5,9,4,10,3,11,12,2,0,1,13,14,0},
};

struct NHuff {
    int mincode[17];
    int maxcode[17];
    int valptr[17];
    quint8 sym[16];
    void build(const quint8 *tree) {
        int counts[16], nsym = 0;
        for (int i = 0; i < 16; ++i) { counts[i] = tree[i]; nsym += counts[i]; }
        for (int i = 0; i < nsym && i < 16; ++i) sym[i] = tree[16 + i];
        int code = 0, j = 0;
        for (int l = 1; l <= 16; ++l) {
            if (counts[l - 1]) {
                valptr[l] = j; mincode[l] = code; code += counts[l - 1];
                maxcode[l] = code - 1; j += counts[l - 1];
            } else maxcode[l] = -1;
            code <<= 1;
        }
    }
};

/* Plain MSB-first bit reader over the raw data (Nikon raw has no byte stuffing). */
struct NBits {
    const uchar *d; qint64 size, pos; quint32 buf = 0; int cnt = 0;
    int bit() {
        if (cnt == 0) { buf = (pos < size) ? d[pos] : 0; ++pos; cnt = 8; }
        --cnt; return (buf >> cnt) & 1;
    }
    quint32 bits(int n) { quint32 v = 0; while (n-- > 0) v = (v << 1) | bit(); return v; }
    int huff(const NHuff &h) {
        int l = 1, code = bit();
        while (l <= 16 && code > h.maxcode[l]) { ++l; code = (code << 1) | bit(); }
        return l <= 16 ? h.sym[h.valptr[l] + code - h.mincode[l]] : 0;
    }
};

/*
    UNCOMPRESSED NEF (Compression 1). The camera's "uncompressed" setting, and the only
    choice on some early bodies (the D2H and D100 mostly shot it). Two layouts, told apart
    by the strip's bytes per row; both validated byte-identical to libraw's raw_image
    (rawpy) on a D2H, a D100, a D2X and a D810:

      packed      rowBytes = W * bps / 8. One MSB-first bit stream, no row padding, in
                  either file byte order (the D2H is MM, the D100 II): 12-bit pixel pairs
                  are AB CD EF -> ABC, DEF. dcraw's packed_load_raw with no load_flags.
      words       rowBytes >= W * 2. One 16-bit word per photosite in the file's byte
                  order, value in the low bits (the D810 stores 14-bit this way).

    Strips are read in order and may be scattered; each holds RowsPerStrip rows (the last
    one fewer). lo is the running minimum, for the black fallback in UnpackCfa.
*/
bool unpackUncompressed(QFile &file, TiffWalk::Reader &r, const TiffWalk::Ifd &ifd,
                        int W, int H, int bps, RawImage &raw, uint16_t &lo, QString &err)
{
    const QVector<quint32> offs = r.u32s(ifd[273]);
    const QVector<quint32> cnts = r.u32s(ifd[279]);
    if (offs.isEmpty() || offs.size() != cnts.size()) {
        err = "NEF: bad uncompressed strip tables."; return false;
    }
    const int rps = ifd.contains(278) ? int(qMin<quint32>(r.scalar(ifd[278]), quint32(H)))
                                      : H;
    if (rps <= 0) { err = "NEF: bad RowsPerStrip."; return false; }
    const qint64 rowBytes = qint64(cnts[0]) / rps;
    const bool words = rowBytes >= qint64(W) * 2;
    if (!words && (rowBytes * 8 < qint64(W) * bps || bps != 12)) {
        err = QString("NEF: uncompressed %1-bit layout not handled (%2 bytes per row).")
                  .arg(bps).arg(rowBytes);
        return false;
    }

    QByteArray data;
    data.reserve(int(rowBytes * H));
    for (int i = 0; i < offs.size() && data.size() < rowBytes * H; ++i) {
        if (!file.seek(offs[i])) { err = "NEF: seek to raw strip failed."; return false; }
        data.append(file.read(cnts[i]));
    }
    if (data.size() < rowBytes * H) { err = "NEF: uncompressed raw data short."; return false; }

    raw.width = W;
    raw.height = H;
    raw.cfa.assign(size_t(W) * size_t(H), 0);
    const uchar *d = reinterpret_cast<const uchar *>(data.constData());
    const bool big = r.big();
    const uint16_t mask = uint16_t((1u << bps) - 1);
    for (int row = 0; row < H; ++row) {
        const uchar *s = d + qint64(row) * rowBytes;
        uint16_t *out = &raw.cfa[size_t(row) * W];
        if (words) {
            for (int col = 0; col < W; ++col, s += 2)
                out[col] = uint16_t((big ? (s[0] << 8) | s[1] : (s[1] << 8) | s[0]) & mask);
        }
        else {
            for (int col = 0; col + 1 < W; col += 2, s += 3) {
                out[col]     = uint16_t((s[0] << 4) | (s[1] >> 4));
                out[col + 1] = uint16_t(((s[1] & 0x0F) << 8) | s[2]);
            }
            if (W & 1) out[W - 1] = uint16_t((s[0] << 4) | (s[1] >> 4));
        }
        for (int col = 0; col < W; ++col) if (out[col] < lo) lo = out[col];
    }
    return true;
}

/*
    THE D100'S MISLABELLED UNCOMPRESSED NEF. Compression says 34713 (Nikon compressed),
    but the strip is packed 12-bit with ONE PAD BYTE after every 15 bytes (every 10
    photosites), over a raw row 6 photosites wider than the IFD's ImageWidth (3034 ->
    3040). libraw tells it apart by size alone -- (W + 9) / 10 * 16 * H == the strip's
    bytes -- and reads it with packed_load_raw, load_flags 1 (dcraw: raw_width =
    (width += 3) + 3). The Huffman decoder read it as noise and failed, so every such
    D100 frame fell back to its 570x375 embedded preview: in Develop, and in the
    devPreview the builder stored (DSC_0671.NEF, 2026-12-03).

    Output is the IFD's own ImageWidth (3034) from column 0, all rows. libraw shows 3
    more (3037), but the D100's other two layouts (Huffman 34713 and Compression 1)
    decode at 3034, as the metadata says: one body, one frame size, whichever way the
    file was saved. Validated byte-identical to libraw's raw_image (rawpy) over the full
    3040 x 2024 frame of six D100 NEFs; every pad byte is 0.
*/
bool isPaddedPacked12(const QVector<quint32> &cnts, int W, int H)
{
    return cnts.size() == 1 && qint64(cnts[0]) == qint64((W + 9) / 10) * 16 * H;
}

bool unpackPaddedPacked12(QFile &file, quint32 dataOff, int W, int H, RawImage &raw,
                          uint16_t &lo, QString &err)
{
    const int rawW = W + 6;                       // whole 10-photosite groups: 3040
    const int groups = rawW / 10;
    const qint64 rowBytes = qint64(groups) * 16;
    if (rawW % 10 != 0) { err = "NEF: padded 12-bit row is not whole groups."; return false; }
    if (!file.seek(dataOff)) { err = "NEF: seek to raw data failed."; return false; }
    const QByteArray data = file.read(rowBytes * H);
    if (data.size() < rowBytes * H) { err = "NEF: padded 12-bit raw data short."; return false; }

    const int outW = W;                           // the IFD's width: 3034
    raw.width = outW;
    raw.height = H;
    raw.cfa.assign(size_t(outW) * size_t(H), 0);
    std::vector<uint16_t> line(static_cast<size_t>(rawW));
    const uchar *d = reinterpret_cast<const uchar *>(data.constData());
    for (int row = 0; row < H; ++row) {
        const uchar *s = d + qint64(row) * rowBytes;
        uint16_t *o = line.data();
        for (int g = 0; g < groups; ++g, s += 16) {   // 15 data bytes + 1 pad
            for (int k = 0; k < 15; k += 3) {
                *o++ = uint16_t((s[k] << 4) | (s[k + 1] >> 4));
                *o++ = uint16_t(((s[k + 1] & 0x0F) << 8) | s[k + 2]);
            }
        }
        uint16_t *out = &raw.cfa[size_t(row) * outW];
        for (int col = 0; col < outW; ++col) {
            out[col] = line[size_t(col)];
            if (out[col] < lo) lo = out[col];
        }
    }
    return true;
}

} // namespace

bool NikonRaw::UnpackCfa(QFile &file, const ImageMetadata &m, RawImage &raw)
{
    using namespace TiffWalk;

    Reader r;
    if (!r.init(&file)) { errMsg = "NEF: not a TIFF file."; return false; }

    /* Find the CFA SubIFD: Compression 34713 (Nikon NEF compressed) or 1 (uncompressed,
       PhotometricInterpretation 32803 = CFA, which tells it apart from an uncompressed
       RGB preview strip). */
    QList<quint32> queue { r.firstIfd() };
    QSet<quint32> seen;
    Ifd ifd0, rawIfd;
    bool haveIfd0 = false, haveRaw = false, compressed = true;
    quint64 bestArea = 0;
    while (!queue.isEmpty()) {
        const quint32 off = queue.takeFirst();
        if (off == 0 || seen.contains(off)) continue;
        seen.insert(off);
        Ifd tags; QList<quint32> subs; quint32 next = 0;
        if (!r.readIfd(off, tags, subs, next)) continue;
        if (!haveIfd0) { ifd0 = tags; haveIfd0 = true; }
        for (quint32 s : subs) queue << s;
        if (next) queue << next;
        const quint32 comp = tags.contains(259) ? r.scalar(tags[259]) : 0;
        const bool isCfa = tags.contains(262) && r.scalar(tags[262]) == 32803;
        if ((comp == 34713 || (comp == 1 && isCfa && tags.contains(279))) &&
            tags.contains(256) && tags.contains(257) && tags.contains(273)) {
            /* Some bodies (e.g. Z9) expose several NEF-compressed SubIFDs -- the full-resolution
               sensor frame alongside smaller or placeholder ones (including a 0x0 entry). Keep the
               largest valid candidate rather than the last seen, which would otherwise land on the
               0x0 IFD and fail the geometry check (UnpackCfa returns false -> preview fallback). */
            const quint64 area = quint64(r.scalar(tags[256])) * quint64(r.scalar(tags[257]));
            if (area > bestArea) {
                rawIfd = tags; haveRaw = true; bestArea = area; compressed = comp == 34713;
            }
        }
    }
    if (!haveRaw) { errMsg = "NEF: no CFA SubIFD."; return false; }

    const int W = int(r.scalar(rawIfd[256]));
    const int H = int(r.scalar(rawIfd[257]));
    const int bps = rawIfd.contains(258) ? int(r.scalar(rawIfd[258])) : 14;
    const quint32 dataOff = r.scalar(rawIfd[273]);
    if (W <= 0 || H <= 0 || (bps != 12 && bps != 14)) { errMsg = "NEF: bad CFA geometry/bps."; return false; }

    /* Navigate the Nikon type-3 MakerNote: IFD0 -> ExifIFD (0x8769) -> MakerNote
       (0x927C). Its data is "Nikon\0" + 2 version bytes + "\0\0" + an embedded TIFF
       whose offsets are relative to that embedded header (base = makerNote + 10). */
    if (!haveIfd0 || !ifd0.contains(0x8769)) { errMsg = "NEF: no ExifIFD."; return false; }
    Ifd exif; QList<quint32> es; quint32 en = 0;
    if (!r.readIfd(r.ifdPointer(ifd0[0x8769]), exif, es, en) || !exif.contains(0x927C)) {
        errMsg = "NEF: no MakerNote."; return false;
    }
    const quint32 mnBase = r.ifdPointer(exif[0x927C]) + 10;
    Reader mr;
    if (!mr.init(&file, mnBase)) { errMsg = "NEF: bad MakerNote header."; return false; }
    Ifd mn; QList<quint32> ms; quint32 mnn = 0;
    if (!mr.readIfd(mr.firstIfd(), mn, ms, mnn)) {
        errMsg = "NEF: bad MakerNote IFD."; return false;
    }

    uint16_t lo = 0xFFFF;                     // running min for the black estimate
    if (compressed && bps == 12 && rawIfd.contains(279)
        && isPaddedPacked12(r.u32s(rawIfd[279]), W, H)) {
        if (!unpackPaddedPacked12(file, dataOff, W, H, raw, lo, errMsg)) return false;
    }
    else if (compressed) {
        if (!mn.contains(0x96)) {
            errMsg = "NEF: no linearization table (0x96)."; return false;
        }

        /* The 0x96 linearization/Huffman metadata. Read enough to cover the optional
           curve+split. */
        const quint32 metaAbs = mnBase + mr.ifdPointer(mn[0x96]);
        if (!file.seek(metaAbs)) { errMsg = "NEF: seek to 0x96 failed."; return false; }
        const QByteArray meta = file.read(2048);
        if (meta.size() < 14) { errMsg = "NEF: short 0x96."; return false; }
        const bool mbig = mr.big();
        auto mg16 = [&](int o) -> int {
            const uchar a = uchar(meta[o]), b = uchar(meta[o + 1]);
            return mbig ? ((a << 8) | b) : ((b << 8) | a);
        };

        const int ver0 = uchar(meta[0]), ver1 = uchar(meta[1]);
        int p = 2;
        if (ver0 == 0x49 || ver1 == 0x58) p += 2110;        // (some bodies) skip to vpred
        int huff = 0;
        if (ver0 == 0x46) huff = 2;
        if (bps == 14) huff += 3;

        int vpred[2][2];
        for (int i = 0; i < 4; ++i) vpred[i >> 1][i & 1] = mg16(p + 2 * i);
        p += 8;

        int maxv = (1 << bps) & 0x7fff;
        std::vector<int> curve(0x10000);
        for (int i = 0; i < 0x10000; ++i) curve[i] = i;     // identity by default
        const int csize = mg16(p); p += 2;
        const int step = (csize > 1) ? maxv / (csize - 1) : 0;
        int split = 0;
        if (ver0 == 0x44 && ver1 == 0x20 && step > 0) {
            for (int i = 0; i < csize; ++i) curve[i * step] = mg16(p + 2 * i);
            for (int i = 0; i < maxv; ++i) {
                const int rmd = i % step;
                curve[i] = (curve[i - rmd] * (step - rmd) + curve[i - rmd + step] * rmd) / step;
            }
            split = mg16(562);                    // offset 562 within the 0x96 block
        } else if (ver0 != 0x46 && csize <= 0x4001) {
            for (int i = 0; i < csize; ++i) curve[i] = mg16(p + 2 * i);
            maxv = csize;
        }
        while (maxv > 1 && curve[maxv - 2] == curve[maxv - 1]) --maxv;

        /* Read the compressed raw data and decode. */
        if (!file.seek(dataOff)) { errMsg = "NEF: seek to raw data failed."; return false; }
        const QByteArray data = file.readAll();
        NBits br{ reinterpret_cast<const uchar *>(data.constData()), data.size(), 0 };

        NHuff h; h.build(kNikonTree[huff]);

        raw.width = W;
        raw.height = H;
        raw.cfa.assign(size_t(W) * size_t(H), 0);
        int hpred[2] = { 0, 0 };

        for (int row = 0; row < H; ++row) {
            if (split && row == split) { h.build(kNikonTree[huff + 1]); maxv += 16 << 1; }
            for (int col = 0; col < W; ++col) {
                const int i = br.huff(h);
                const int len = i & 15, shl = i >> 4;
                int diff = ((int(br.bits(len - shl)) << 1) + 1) << shl >> 1;
                if (len > 0 && (diff & (1 << (len - 1))) == 0) diff -= (1 << len) - (shl ? 0 : 1);
                if ((col & ~1) == 0) { vpred[row & 1][col] += diff; hpred[col] = vpred[row & 1][col]; }
                else                   hpred[col & 1] += diff;
                int val = hpred[col & 1];
                if (val < 0) val = 0;
                const uint16_t out = uint16_t(curve[val & 0x3FFF]);
                raw.cfa[size_t(row) * W + col] = out;
                if (out < lo) lo = out;
            }
        }
    }
    else if (!unpackUncompressed(file, r, rawIfd, W, H, bps, raw, lo, errMsg)) return false;

    /* CFA phase. Most Nikon bodies are RGGB, but older sensors start the active area on a
       different Bayer phase (D100 is GRBG, D2H is GBRG); decoding those as RGGB swaps the
       green photosites into the red/blue channels and renders greens as magenta. The raw
       SubIFD's CFAPattern (tag 0x828E, plane colors 0=R,1=G,2=B over the 2x2
       CFARepeatPatternDim) carries the true phase, so read it and fall back to RGGB only
       when it is absent or not one of the four Bayer phases. */
    raw.pattern = CfaPattern::RGGB;
    if (rawIfd.contains(0x828E)) {
        const QByteArray cfa = r.bytes(rawIfd[0x828E]);
        if (cfa.size() >= 4) {
            const uint8_t pc[4] = { uint8_t(cfa[0]), uint8_t(cfa[1]),
                                    uint8_t(cfa[2]), uint8_t(cfa[3]) };
            const CfaPattern pat = cfaPatternFromPlaneColor(pc);
            if (pat != CfaPattern::Unknown) raw.pattern = pat;
        }
    }
    raw.white = uint16_t((1u << bps) - 1);

    const QString model = (haveIfd0 && ifd0.contains(272)) ? r.ascii(ifd0[272]) : QString();

    /* Active-area crop. Most NEFs store exactly the active area, but a number of bodies
    pad the frame with non-image columns that, demosaiced, fringe the left/right edges
    magenta (the pad sits at or below black, so after black subtraction the red/blue
    white-balance gains amplify what is left into magenta noise). libraw crops these to a
    per-model active area; mirror its margins here. Margins are even, so the CFA phase at
    the cropped origin is unchanged (the CFAPattern read above still holds). Add a row
    per affected model as encountered.

   The pad is not always optical black: the D800/D800E store 7424 columns for a
   7378-column active area, and the 46-column tail is 14 columns of a constant 600, then
   2 saturated (16382) columns, then 30 columns of literal 1. Only the right edge is
   padded on that body (the left column and every row carry image data), which is why it
   showed a single magenta stripe down the right side. */
    {
        int left = 0, top = 0, cw = W, ch = H;
        // libraw margins
        if (model == "NIKON D2H" && W == 2496 && H == 1648) { left = 6; cw = 2482; }
        /* D2X: 8 non-image columns on the right (libraw width 4312), the same in a
           compressed and an uncompressed file; measured 2026-11-27. */
        if (model == "NIKON D2X" && W == 4320 && H == 2868) cw = 4312;
        /* libraw trims 46 columns off the right for the D3200/D600/D800/D800E; only the D800E is
           verified here against a real file, so add the others when a sample turns up. */
        if ((model == "NIKON D800" || model == "NIKON D800E") && W == 7424 && H == 4924) cw = 7378;
        if (left != 0 || top != 0 || cw != W || ch != H) {
            std::vector<uint16_t> cropped(size_t(cw) * size_t(ch));
            for (int y = 0; y < ch; ++y) {
                const uint16_t *src = &raw.cfa[size_t(y + top) * W + left];
                uint16_t *dst = &cropped[size_t(y) * cw];
                for (int x = 0; x < cw; ++x) dst[x] = src[x];
            }
            raw.cfa.swap(cropped);
            raw.width = cw;
            raw.height = ch;
            /* Re-measure the running minimum over the ACTIVE area. The pad can read below the true
               pedestal (the D800E tail is full of 1s), which would otherwise pin the
               self-calibrated black fallback below black on every body that lacks tag 0x3d. */
            lo = 0xFFFF;
            for (uint16_t v : raw.cfa) if (v < lo) lo = v;
        }
    }

    /* Black level. Modern bodies record the per-channel pedestal in MakerNote tag 0x3d (4 SHORTs;
       e.g. D850 400, D810 600, Z9 1008); use it directly. The decoded frame minimum is a poor
       substitute -- a single sub-pedestal hot/noisy pixel drags it below the true black, so the
       shared SubtractBlack then under-subtracts and the image renders washed-out and low-contrast
       (seen on the D850, whose darkest pixel was 78 vs a true 400). Older bodies (D2H, D100, D800E)
       omit 0x3d and have a ~0 pedestal, so fall back to the decoded minimum (at/near zero there).

       0x3d is always written in the body's NATIVE 14-bit units, even when the frame was shot as a
       12-bit NEF -- the 12-bit samples are the 14-bit readout shifted down two stops, so the tag
       must be shifted the same way. Taking it at face value on a 12-bit file subtracts 4x the true
       pedestal and clamps everything but the specular highlights to zero: the frame renders nearly
       black with a heavy green cast, because the green photosites sit ~40% above red/blue and are
       the only ones left above the clamp (seen on a 12-bit D7200, tag 600 vs a true ~150). */
    bool haveBlack = false;
    if (mn.contains(0x3d)) {
        const QVector<quint32> bl = mr.u32s(mn[0x3d]);
        if (bl.size() == 4) {
            const int shift = 14 - bps;                  // bps is 12 or 14 (validated above)
            for (int i = 0; i < 4; ++i) raw.black[i] = uint16_t(bl[i] >> shift);
            haveBlack = true;
        }
    }
    if (!haveBlack)
        for (int i = 0; i < 4; ++i) raw.black[i] = lo;   // self-calibrated fallback (no 0x3d)

    /* As-shot white balance and the model matrix. One definition, shared with the
       Apple Core Image engine, which has no unpack of its own -- see
       NikonRaw::ReadAsShotColor and RawFormat::ReadAsShotColor. */
    {
        RawSensorInfo ci;
        if (ReadAsShotColor(file, m, ci)) {
            for (int i = 0; i < 4; ++i) raw.camMul[i] = ci.camMul[i];
            if (ci.hasColorMatrix)
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) raw.xyzToCam[i][j] = ci.xyzToCam[i][j];
        }
    }

    return true;
}

/*
    NEF color without a decode: MakerNote tag 0x0C (or the older 0x97 ColorBalance
    block) for the as-shot multipliers, plus the per-model XYZ->camera matrix.

    Split out of UnpackCfa so the Apple Core Image engine -- which never calls UnpackCfa
    -- can still tell Develop what the camera metered. Before this, every NEF opened
    under that engine showed WhiteBalance::resolve's 6500 K / 0 fallback instead of its
    real balance. See RawFormat::ReadAsShotColor.
*/
bool NikonRaw::ReadAsShotColor(QFile &file, const ImageMetadata &m, RawSensorInfo &info)
{
    Q_UNUSED(m)
    using namespace TiffWalk;

    Reader r;
    if (!r.init(&file)) return false;

    Ifd ifd0; QList<quint32> subs; quint32 next = 0;
    if (!r.readIfd(r.firstIfd(), ifd0, subs, next)) return false;

    const QString model = ifd0.contains(272) ? r.ascii(ifd0[272]) : QString();
    info.hasColorMatrix = xyzToCamForModel(model, info.xyzToCam);

    /* IFD0 -> ExifIFD (0x8769) -> MakerNote (0x927C). The Nikon type-3 MakerNote is
       "Nikon\0" + 2 version bytes + "\0\0" + an embedded TIFF whose offsets are relative
       to that embedded header (base = makerNote + 10). */
    if (!ifd0.contains(0x8769)) return info.hasColorMatrix;
    Ifd exif; QList<quint32> es; quint32 en = 0;
    if (!r.readIfd(r.ifdPointer(ifd0[0x8769]), exif, es, en) || !exif.contains(0x927C))
        return info.hasColorMatrix;

    Reader mr;
    if (!mr.init(&file, r.ifdPointer(exif[0x927C]) + 10)) return info.hasColorMatrix;
    Ifd mn; QList<quint32> ms; quint32 mnn = 0;
    if (!mr.readIfd(mr.firstIfd(), mn, ms, mnn)) return info.hasColorMatrix;

    /*
        Modern bodies store green-normalised multipliers UNENCRYPTED in MakerNote tag 0x0C
        (WhiteBalanceRBLevels, 4 RATIONALs in order R, B, G1, G2) -- the values libraw
        reports as cam_mul, no decryption needed. Older bodies (D2H, D100) have no 0x0C
        and carry WB in the ColorBalance block 0x97 instead; its early pre-encryption
        versions ("0100".."0103") hold the same RGGB levels as 16-bit ints at a fixed
        offset (layout ported from dcraw's parse_makernote). Without this the
        matrix-derived neutral WB is used, giving a warm cast.
    */
    if (mn.contains(0x0C)) {
        const QVector<double> wb = mr.reals(mn[0x0C]);

        /* Order R, B, G1, G2. Some bodies (D100) store only R/B and leave the green
        entries 0, meaning "green-normalised to 1"; substitute 1.0 rather than rejecting
        the tag (a zero green multiplier would otherwise drop the WB and leave a heavy
        green cast). */

        if (wb.size() >= 2 && wb[0] > 0 && wb[1] > 0) {
            const double g1 = (wb.size() >= 3 && wb[2] > 0) ? wb[2] : 1.0;
            const double g2 = (wb.size() >= 4 && wb[3] > 0) ? wb[3] : g1;
            info.camMul[0] = float(wb[0]);               // R
            info.camMul[1] = float(g1);                  // G1
            info.camMul[2] = float(wb[1]);               // B
            info.camMul[3] = float(g2);                  // G2
        }
    } else if (mn.contains(0x97)) {
        const QByteArray cb = mr.bytes(mn[0x97]);
        const bool be = mr.big();
        /* Per dcraw: the 4 ASCII version bytes select the offset and the file order of the four
           levels. iR/iG1/iB/iG2 are their indices within the 4-short run at that offset. */
        int off = -1, iR = 0, iG1 = 1, iB = 2, iG2 = 3;
        if (cb.size() >= 4) {
            const QByteArray ver = cb.left(4);
            if      (ver == "0100" && cb.size() >= 80) { off = 72; iR=0; iB=1; iG1=2; iG2=3; }
            else if (ver == "0102" && cb.size() >= 18) { off = 10; iR=0; iG1=1; iG2=2; iB=3; }
            else if (ver == "0103" && cb.size() >= 28) { off = 20; iR=0; iG1=1; iB=2; iG2=3; }
        }
        /* "0200".."0216" are ENCRYPTED (dcraw's buf97 path): the key is the serial and
           the shutter count, as for LensData, and the run's offset and order come from
           dcraw's per-version index string. Every body that writes 0x0C skips all this;
           the D50 ("0205") does not, and rendered on the matrix neutral without it. */
        QByteArray plain;
        if (off < 0 && cb.size() >= 4 && cb.left(2) == "02") {
            bool okVer = false;
            const int v = cb.left(4).toInt(&okVer) - 200;
            static const char idx[] = "66666>666;6A;:;55";
            if (okVer && v >= 0 && v <= 16 && mn.contains(0xA7)) {
                const int i = idx[v] - '0';
                /* The keystream starts at block byte 4 for 0205 and 284 for the rest;
                   nikonDecrypt starts it at its own byte 4, so shift the block. */
                const int base = v == 5 ? 0 : 280;
                if (cb.size() >= base + 4 + (i & -2) + 8) {
                    const QString sn = mn.contains(0x1D) ? mr.ascii(mn[0x1D]).trimmed()
                                                         : QString();
                    bool snIsNumber = false;
                    uint32_t serial = sn.toUInt(&snIsNumber);
                    if (!snIsNumber) serial = model.trimmed().endsWith("D50") ? 0x22 : 0x60;
                    plain = Nikon::nikonDecrypt(cb.mid(base), mr.scalar(mn[0xA7]), serial);
                    off = 4 + (i & -2);
                    /* File order R, G1, G2, B; (i & 1) swaps R/G1 and G2/B (dcraw's
                       c ^ (c >> 1) ^ (i & 1)). */
                    if (i & 1) { iR = 1; iG1 = 0; iG2 = 3; iB = 2; }
                    else       { iR = 0; iG1 = 1; iG2 = 2; iB = 3; }
                }
            }
        }
        const QByteArray &src = plain.isEmpty() ? cb : plain;
        auto w16 = [&](int o) -> int {
            const uchar a = uchar(src[o]), b = uchar(src[o + 1]);
            return be ? ((a << 8) | b) : ((b << 8) | a);
        };
        if (off >= 0) {
            const int R = w16(off + 2*iR), G1 = w16(off + 2*iG1),
                      B = w16(off + 2*iB), G2 = w16(off + 2*iG2);
            if (R > 0 && G1 > 0 && B > 0) {
                info.camMul[0] = float(R);  info.camMul[1] = float(G1);
                info.camMul[2] = float(B);  info.camMul[3] = float(G2 > 0 ? G2 : G1);
            }
        }
    }
    return true;
}
