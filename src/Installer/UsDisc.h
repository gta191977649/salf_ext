#pragma once
namespace stories::install
{
    inline constexpr char DiscFileName[] = "Grand Theft Auto - Vice City Stories (USA).iso";
    inline constexpr char LibertyImageHash[] = "9e45271f8835f6b77213c8a7ff3bd1e4307fffa9c3f4434cf8498a5a7b59c4fe";
    inline constexpr char ViceImageHash[] = "fe912fa878e0a3179088a83f4f114b3d463520a60f78dfd0366c9f4ff25a689a";
    inline constexpr char mainHash[] = "3cd356b27e6abedbcc59422840d96d31685f9de6911f9b968e544d5ce1ffdb32";
    inline constexpr char exeHash[] = "3b43be57d60a29df35e41504d67bbf728d5ce2fc5aab6bbf928cbbc5963fe547";
    inline constexpr char gxtHash[] = "57dab4df58c59b222a1c4cb3bdce074e3a12cc0cee643bc30f7c5ff2f9ac38af";
    struct tStreamInfo
    {
        const char* name;
        unsigned size;
        const char* hash;
    };
    // CDSTREAM.IRX, immediately after the last tunable station on each disc.
    inline constexpr tStreamInfo ambience[] = {
        {"CITY", 21954560, "eae0705d9e10fa59c8f6c552c7e4731f7a0c7718ab2b9b469848fb0e4025e93b"},
        {"WATER", 23117824, "a1536e1d37a985ec175c2f102b90d2510dde151f747dfb9d19f19800cfd6eff1"},
        {"SAWMILL", 4145152, "574c2112283f64ff088db4ddb0d5dd2c238655300705d8de77bf8c1bef6ef18d"}
    };
    inline constexpr tStreamInfo stations[] = {
        {"FLASH", 142262272, "37986ea6399861a47e6057dd06715503e2c74a0ac4dccb5557fcdd7787000342"},
        {"VROCK", 130940928, "f86600aed5c94491fbf205016b47fa666694f21f8fe0e185999bac05cb9d046e"},
        {"PARADISE", 90603520, "18456a8fad980c54eba9bdfc4d4246617f474e5051806cd0dee77e6b53525c7c"},
        {"VCPR", 142606336, "c5d0b8b295eceee8a3c555e3b5250f378d5497cd29ec86b241dc4b4b1db64819"},
        {"VCFL", 85377024, "9216dd484045b9e5ff9ca71d5659f1a44b9ec47e6058b044b5dd168baf52da83"},
        {"WAVE", 131645440, "4e728171494d3dcf4edf3a66341cf84a57862f612d2c57f9b699d6cf8a061176"},
        {"FRESH", 65257472, "5a830c1b6c96703fd2730a5be6f5edf20bd79bcd39ee8deb5dd90f07bb885070"},
        {"ESPANT", 66994176, "48b844267056ac263d37592ce3056cad278fe81a6fee374a9933d255cc568b16"},
        {"EMOTION", 151650304, "5477169011f11a07317f2d78ba578181abbc4d946b21e9547c639afbb9407e9a"},
    };
    // SLUS-21590 CDSTREAM.IRX, 40-byte entries. Keep the disc's stream IDs.
    struct tScriptStream
    {
        unsigned id;
        const char* name;
        unsigned size;
        const char* hash;
    };
    inline constexpr tScriptStream scriptStreams[] = {
        {21, "AMB_BIKR", 2916352, "19dc24e9fce16c60c3be337f53146f14d9cb72ddbf7f898006aa4a69a94829c7"},
        {22, "CONSTRCT", 2539520, "aa72a5ae10ec44ae27095a8054a312a19d37a7a06d475a141a345c726c1a2edb"},
        {23, "PHILCOL", 14073856, "99ff77d6665cdf22329f5d011a9ad192e24584fef5ed365b9f1d74680ba852e8"},
        {24, "MALL_1", 5767168, "978568efd4484d7d09281e1513d7a5cab25f760f2fc982993dede6afb6453019"},
        {25, "MALL_2", 7634944, "39f8cc4853cac670aafd5e91186d56b1f1f71b46878cc4aa2ca43f7ad0f8cf84"},
        {26, "MALL_3", 4538368, "1d1999ca53f95c4d46ed025e00c30637cf0a1ec9c5a7f84e270518400c0b18ad"},
        {27, "MALL_4", 4784128, "cf80b089ebef05cb70748f9c2a3b21a6274c30895ca062996ade4af72dfc9afa"},
        {28, "MALL_5", 6733824, "5e28f5e8fa02a2b423516c0a4a212cc6505d78dae618d1f247909e42531aed81"},
        {29, "CROWD", 2588672, "d9f3d57ced44a4490d306542ae7ed8f5410fb653ca85cf34fa2d81ce82ce6b99"},
        {33, "NEWS_1", 1114112, "ad1ddd880fafc992378178133e3fa89a818f477766dd032be7eb71928a274ac8"},
        {34, "NEWS_2", 1114112, "5ce0e9a36b5c865a2fd25c7a9ae0c15c873aaf4cbb9bdc4560691677b8376257"},
        {35, "NEWS_3", 933888, "554d231ad99d48659442aa24806a93974a4b2f541e844f7b2001318e78fc7942"},
        {36, "NEWS_4", 1048576, "acf7ef438ad1d9addd8a6914855fda48fe58ab79b10a03da3a48078b62273076"},
        {37, "NEWS_5", 1097728, "3badba94e75ea663c680a60443e483d95d339c7af4948116225c2ccc5be83ad5"},
        {38, "NEWS_6", 1130496, "f2d37c10103f85a8dcbb88f551d081e156783055449686253bb41a992e5e3862"},
        {39, "NEWS_7", 1015808, "69359809578b549812f3f943e8dd9a6c3fd8ad4addd533832ace92c57c97de85"},
        {40, "NEWS_8", 1081344, "cc0b521706179c2408eee256d859e70d1f3bb9d8b66f118fdd85df4d24e25691"},
        {41, "NEWS_9", 1081344, "bb110a582c4cb9a643a3d42552f5188f4f4608e56902fc141bda4d02ba249bb9"},
        {42, "NEWS_10", 1081344, "837a27eb2cee7dd62085a992e3c2a28149c1dbf582b20e0a40bc8b7ecbcb7371"},
        {43, "NEWS_11", 1130496, "d3e444edfb6c56214e4f4799a35702156e4d8d7a815d88f3c0b019dfe9458cd4"},
        {44, "NEWS_12", 1097728, "ce469f6c12defc6f5736de9e570f2ebe98005690dbe9b26c2f4f77be21a25641"},
        {45, "NEWS_13", 1032192, "47ac54f64062c3e17c69af6c127d629bd1b4acd7e8f2f0689c11d44ceaf7139e"},
        {46, "NEWS_14", 1048576, "0848ce5da4636eef3305af1f086114bfbb6cee264a4e072ddcc47f45bc1774c3"},
        {47, "NEWS_15", 1146880, "1157c33853edf21bc447ae386104e4fd4789071c6eef1b104c3053bcf3690211"},
        {48, "NEWS_16", 983040, "a15bb520189a4219b5b288aef7e61c901a30a1c74b1f76ca26315a722d7bce86"},
        {49, "NEWS_17", 1064960, "7ad5fd0680845915ccb501a418fc410a4c337c2218dfb0e0f2e15f70a0a018af"},
        {50, "NEWS_18", 1015808, "a903eec6324fa3f9cb369e5aad1c041ea62d8124699f21bec2a308a2c34bf73a"},
        {51, "NEWS_19", 1245184, "64b5ea95f342b57234b07c33aef37b56681e442961eb0867af7831a591e67a27"},
        {52, "NEWS_20", 1015808, "a24c1caf67b1a7caf983376da45d14e2caca11a9eef2303fd53a184e47c19286"},
    };
    // Verified SLUS-21590 cutscene streams. PS2 disc aliases differ from the MOCAP scene keys.
    struct tSceneStream
    {
        const char* scene;
        const char* member;
        unsigned size;
        const char* hash;
    };
    // CDSTREAM.IRX stream 109, selected by 0x366D40 in SLUS-21590.
    inline constexpr tSceneStream endGame{
        "THEME", "AUDIO/MUSIC/THEME.VB", 3047424,
        "f328ddffba240dd3e3959a0690bae56b6afb86f4c6fa2ed244b30260fca50065"};
    inline constexpr tSceneStream missionPassed{
        "MISCOM2", "AUDIO/MUSIC/MISCOM2.VB", 147456,
        "415695b8fb4b88d247d309c30a828e8149930a7c61e866fb288dc9f6d4d8c658"};
    inline constexpr tSceneStream sceneStreams[] = {
        {"BRYB1", "AUDIO/CUTSCENE/BRYB1.VB", 1900544,
         "477d033145afdbcd6ded9e18fc7702dc305526220f09983b0b6541b104bfb6ce"},
        {"DIAC1", "AUDIO/CUTSCENE/DIAC1.VB", 3473408,
         "4d0d86fa74f52e6ba8601397bcd197a0a986170e4cd1edfa88442cc0ca407b2f"},
        {"DIAC2", "AUDIO/CUTSCENE/DIAC2.VB", 2654208,
         "a97e522916e4f9de24bda61db1b647046dc9f4077b067596655d13bf87d79d5c"},
        {"DIAC3", "AUDIO/CUTSCENE/DIAC3.VB", 3375104,
         "e97048634a1d4b62cc9bedc688427c8f19570487c13853ddf64af2829d7500af"},
        {"DIAC4", "AUDIO/CUTSCENE/DIAC4.VB", 3244032,
         "b2de2379007c217baefc264bf4faf3f2dd3a19c7040dfe7510e0ac4b0107a3da"},
        {"DIAC5B", "AUDIO/CUTSCENE/DIAC5B.VB", 3538944,
         "5e6d189fd2b726333c16c74bd31b570943f5bfcd9b62fe8fc6a7ab9acc1b3ac8"},
        {"JERA1", "AUDIO/CUTSCENE/JERA1.VB", 5128192,
         "a5019e202274746d90b375fcda20ff340f30b6ba99e50c15ffa3f466fe1b9c23"},
        {"JERA2", "AUDIO/CUTSCENE/JERA2.VB", 3506176,
         "0c36d6fa70238a373ae76acf1a8b3c887bcab79ac2d603fb38c9fdef3c8f49a0"},
        {"JERA3", "AUDIO/CUTSCENE/JERA3.VB", 4210688,
         "3602518eca5eb95cca508f3141eb7bebfd34baf60203121502c0f4251d1400ce"},
        {"LANB1", "AUDIO/CUTSCENE/LANB1.VB", 3080192,
         "def5b796a1814cdb80d695ceeac5a7bc19f28d93987278b061344f9a9b5288bc"},
        {"LANB2", "AUDIO/CUTSCENE/LANB2.VB", 2424832,
         "f289c5e3c56cfcc48d5004e4ee8b6e6a1c1467d0dd49242c7c884d7c59db7b14"},
        {"LANB4", "AUDIO/CUTSCENE/LANB4.VB", 2097152,
         "f6e2472532a02b61c40bc13eb7e6ce6bef47466e1bdcb5a88418a5f80d43919b"},
        {"LANB5", "AUDIO/CUTSCENE/LANB5.VB", 3031040,
         "824ed170360f953c24e24cbf0a8b4cc16ecc1ebb49c47a76b8e65f93067e0844"},
        {"LANB6", "AUDIO/CUTSCENE/LANB6.VB", 2473984,
         "6648576a7837ac33711a5096a29ad1cd6da46ccec25e8bcf424e298dd550052f"},
        {"LANC1", "AUDIO/CUTSCENE/LANC1.VB", 2228224,
         "314f77937a918a411becd3fc6d289fe5e4e607f6426c9ef62583e2f1773b650b"},
        {"LANC11A", "AUDIO/CUTSCENE/LANC11A.VB", 2506752,
         "6aff986311ce0169a31a1105f9df696af21ea6ffd6e489d6c62fa7cb7a22045b"},
        {"LANC11B", "AUDIO/CUTSCENE/LANC11B.VB", 3686400,
         "1bc1046c66d05541753ad62de3f5a47d34c9fbb3f86a081945f792e9aa7605bd"},
        {"LANC3", "AUDIO/CUTSCENE/LANC3.VB", 3260416,
         "599462899c716f7da8efbaa965843e2ee3a93dbcf7fa0052e2964b7cc287b2cb"},
        {"LANC4", "AUDIO/CUTSCENE/LANC4.VB", 1048576,
         "150b5315b9b5dafeab7f9436974b7be80cb2f7be71dbfcf6d8437f48386c01ec"},
        {"LANC5", "AUDIO/CUTSCENE/LANC5.VB", 3047424,
         "bc8b8678cf5324f25e706e9fdab396022f450a0fffdc0a59d0dc8b757cd031e5"},
        {"LANC6", "AUDIO/CUTSCENE/LANC6.VB", 3932160,
         "9d9e56fca0db5789c8ba8bdf4a4c95ee8930c1aa87de344cc92e4c79123e23ee"},
        {"LANC8", "AUDIO/CUTSCENE/LANC8.VB", 2228224,
         "ea9a9af62cb1375fc5205aea136e998eba521081c07bed2a8397980f66abfb89"},
        {"LOUA1", "AUDIO/CUTSCENE/LOUA1.VB", 4423680,
         "884df3ae2962dc2fb95312804f28b8f016bb065cf3a97e13f9ba10d12aa41214"},
        {"LOUA2", "AUDIO/CUTSCENE/LOUA2.VB", 1490944,
         "0331e70ce04fb4938ea99b7e373b0531059f8e0fb5d2d2843f35b0a8bee2cfe0"},
        {"LOUA3", "AUDIO/CUTSCENE/LOUA3.VB", 1507328,
         "d5884eb71a45d657dc7808460ffb07d01052bc9cd1dac704a307b893aabaebe6"},
        {"MARA1", "AUDIO/CUTSCN2/MARA1.VB", 3260416,
         "90d1a27ee1c3caacc6f41f945fb93537a926676e4487a60b3275c9308c14e265"},
        {"MARA2", "AUDIO/CUTSCN2/MARA2.VB", 3293184,
         "c4ac0467157b1ee7436b0214a12764546ad4b0fe9ab4cdee089e2bc64ef721da"},
        {"MARA5", "AUDIO/CUTSCN2/MARA5.VB", 1966080,
         "07f53d3d251a154895b067149ed6254de178f6dda7c229b1562536fdf144a35b"},
        {"MENC1", "AUDIO/CUTSCN2/MENC1.VB", 2162688,
         "3b0bdf9fc96ed4e9a13373a1cf2b113d30b1dca6ecc0ac0c40b0b333c9f62891"},
        {"MENC2", "AUDIO/CUTSCN2/MENC2.VB", 2588672,
         "39f55684c101a5d0cf1e0b2cf1f053ecf8b85754a8f452af1aa28f3a9a02927a"},
        {"MENC3", "AUDIO/CUTSCN2/MENC3.VB", 3473408,
         "7bfd3bdd1ec4bfa048ea63c3b341e8485b74632b57c0270f6f8604fad790b2a4"},
        {"MENC5", "AUDIO/CUTSCN2/MENC5.VB", 2539520,
         "145d3ec3aaf0fb3fc9febbf9853714169ad6e393935a75ebda0d496decc89907"},
        {"MENC6", "AUDIO/CUTSCN2/MENC6.VB", 2965504,
         "47466478b7b15af0c8efaf192d50ed37b57dcc0aaf5f6819f7c75ecc1af5b3f9"},
        {"PHILA1", "AUDIO/CUTSCN2/PHIA1.VB", 2867200,
         "d03d8103903233a4f234f21ee1cbdce1e656cbc9a3e0b673849923303fda3a74"},
        {"PHILA2", "AUDIO/CUTSCN2/PHIA2.VB", 3702784,
         "20b2ea458cbbb400d7afaa8fc7be8524cb841a5b216674279247fd6e1e2af901"},
        {"PHILA3", "AUDIO/CUTSCN2/PHIA3.VB", 2965504,
         "a84bfb3037f331c987dce3f38f073b967b1eb77331ae81ade66919625e9185c1"},
        {"PHILA4", "AUDIO/CUTSCN2/PHIA4.VB", 2539520,
         "1c8d6e409d03e1e6028bf8da667b0ab5f600c7a308fb6a51acbfdabb2ca210d2"},
        {"RENIC1", "AUDIO/CUTSCN2/RENC1.VB", 4243456,
         "90268e5442bfb4d86671c04e5459c50e99b0190be0e378fe3b8a3c3c81fd5a16"},
        {"RENIC2", "AUDIO/CUTSCN2/RENC2.VB", 2670592,
         "15e30e6eb52f6019bfb333125aae8c1172e9f0cb6fabaddf3de28f82de392353"},
        {"RENIC3", "AUDIO/CUTSCN2/RENC3.VB", 2490368,
         "15badece491fa0a65e951775c8be39db80736497c1213507d8f121387c786af5"},
        {"RENIC4", "AUDIO/CUTSCN2/RENC4.VB", 2867200,
         "c4578b490be75757a06401fb330f575949a902da477191b7c3b961ac7cc35ce6"},
        {"RENIC5", "AUDIO/CUTSCN2/RENC5.VB", 3178496,
         "40e1868e3a724bbc30de6431b08eadd5b02d1ecc88a7d31c10f653f38390f5a0"},
        {"RENIC6", "AUDIO/CUTSCN2/RENC6.VB", 2080768,
         "a21ef9dd6dc9a2ac98e22a15e7719445f4dace02de51da828f804cd36845aa45"},
        {"RENIC7", "AUDIO/CUTSCN2/RENC7.VB", 2146304,
         "1f6852877dc24246afa3bd2c066fcdc29ce3b1e5ec80f7ec40f36e4e06ec1700"},
        {"UMBB1", "AUDIO/CUTSCN2/UMBB1.VB", 2310144,
         "9728ec3319bab2d82e783fdf735a8e1181682dfbbdc2d29c3313d93039b212ef"},
        {"UMBB2", "AUDIO/CUTSCN2/UMBB2.VB", 2834432,
         "7bc322ccc668c108511c97a5392f9f051a2191d69c0cd0d2ad444168b6242532"},
        {"UMBB3", "AUDIO/CUTSCN2/UMBB3.VB", 2736128,
         "bfe5bd772e12e2767858372485f8f319e92db582146a8026f13d4ed25de19cc1"},
        {"UMBB4", "AUDIO/CUTSCN2/UMBB4.VB", 2752512,
         "0beac6823186dc5906adab9e09acd02f1a87d0ad4e463302d2d64fe62388bd62"},
    };
} // namespace stories::install
