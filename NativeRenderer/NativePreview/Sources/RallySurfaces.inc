// SPDX-License-Identifier: GPL-3.0-only
// Walls and grounds up close: a grain of the same material lies in the world
// (rallySurfaceFragment in World.metal). This file says what is made of what.

enum class Stuff { Plain,Asphalt,Gravel,Dirt,Sand,Grass,Heath,Snow,Ice,Paving,Masonry,Rock,Sandstone,Wood,Plaster };

struct StuffLook { NSString *grain; float tile,relief,contrast,gloss,uneven; };    // the tile in units of the game, 256 a metre
static StuffLook stuffLook(Stuff stuff) {
    switch(stuff){
        case Stuff::Asphalt:return {@"grain-asphalt.png",640,.42f,.15f,.10f,.50f};
        case Stuff::Gravel:return {@"grain-gravel.png",900,.52f,.13f,.03f,.50f};
        case Stuff::Dirt:return {@"grain-dirt.png",760,.72f,.15f,.02f,.55f};
        case Stuff::Sand:return {@"grain-sand.png",820,.62f,.12f,.02f,.55f};
        case Stuff::Grass:return {@"grain-grass.png",780,.80f,.24f,0,.55f};
        case Stuff::Heath:return {@"grain-heath.png",900,.85f,.24f,0,.55f};
        case Stuff::Snow:return {@"grain-snow.png",560,.46f,.08f,.12f,.50f};
        case Stuff::Ice:return {@"grain-snow.png",900,.22f,.05f,.34f,.40f};
        case Stuff::Paving:return {@"grain-stone.png",620,.36f,.10f,.05f,.22f};
        case Stuff::Masonry:return {@"grain-stone.png",560,.34f,.10f,.02f,.18f};
        case Stuff::Rock:return {@"grain-stone.png",1100,.80f,.18f,.02f,.55f};
        case Stuff::Sandstone:return {@"grain-sandstone.png",1150,.75f,.16f,.01f,.55f};
        case Stuff::Wood:return {@"grain-wood.png",480,.32f,.13f,.03f,.25f};
        case Stuff::Plaster:return {@"grain-gravel.png",420,.12f,.04f,0,.15f};
        case Stuff::Plain:break;
    }
    return {nil,1,0,0,0,0};
}

// Keyed like ChinaMaterials.inc by the digest of a picture, without its pixels.
// These are the largest surfaces of every course, and lettering and water that
// have to stay as they are. The rest follows below.
static std::optional<Stuff> knownStuff(NSString *digest) {
    if(![digest isKindOfClass:NSString.class] || digest.length!=64)return {};
    static const std::map<std::string,Stuff> known={
        // Wales
        {"5b943d733b47ac81ce869a0517a2d3e7b8764478c967458e7bb4f00cd1cacea2",Stuff::Plain},
        {"6b6ef73652375888bfbca9475011c0fab521a58b74d6da21c12458ee01e0d6e6",Stuff::Plain},
        {"c484720ed91a433e88b6beda763d49e3e1d499e98be3027434c2cc9276dbdfc8",Stuff::Plain},
        {"2154797524119610ce84fce05cc18a8da6375b7d5f2a4e2665fd9568b43a8860",Stuff::Asphalt},
        {"8f546b20e702f3bc8dc12d8dc416ea140830c674acce718ab32ccb91e47670f1",Stuff::Asphalt},
        {"2ae11a8a1c27ff10e9132f2127685c6cfbc20e51df027b34dc5348701ce24859",Stuff::Gravel},
        {"9cf78da4d83168ce78b855cb54ae7a55f1a6a95b677383e4dbbfb7018c9c366d",Stuff::Gravel},
        {"a29fdd63891f2afaedf6b2a9a0a25401cff2bf39885ea868dca53b19657e01ea",Stuff::Gravel},
        {"c8ccc1a082f86b100500e44a52d8c76cc88cc359a592215d9bb50adc579adc0c",Stuff::Gravel},
        {"d1baf82baf9c9bc05c4eaf47a29ed9c6f63cb8e1394daf963578de12db8b130a",Stuff::Gravel},
        {"15e96d24c9e71bde6da5948a29208e1662442a6a1278a5e5152a36d49ecf8c6e",Stuff::Heath},
        {"62a9ec56ab64b22141f459f154aceb76a0114d6537b0c48269caaf8688d3667b",Stuff::Heath},
        {"85dcfd5a7c7dfdc549f46f80a534c7d068301dc6f4b6e937cd63674c80c60f3d",Stuff::Heath},
        {"d0e60719d2792d2dca16f60168db0709e3b9cdcaa9471cc746665b115aa026e1",Stuff::Heath},
        {"f2063446fa9157734a13db136aedff614128c680dca9955c77b8c16677598e3e",Stuff::Heath},
        {"57ad8ade5ab970ab2b4b6e234097a8fb8cbb9d98598cc4ea5c1f0c114776efa2",Stuff::Paving},
        {"7d426ceb693c78ea503af3fb6330a6ace70f677554208dd30dfd5ccc09636449",Stuff::Paving},
        {"1068c35d4b4096116c5b528c50d1f3c3ed822b008fa39b603554314fd765667f",Stuff::Masonry},
        {"1185b97210cde34842f3f8fe54f7d0985b7dde624616a890e51eb334e7c208d8",Stuff::Masonry},
        {"1e1ada74b13129d4df271a81b28f93bc766096d43a3e4c1fcca007a1a1d2f470",Stuff::Masonry},
        {"2cbafd5c66e20404b3e1f4ff62abad7681bd12899704c9b1854caeaf0232a99d",Stuff::Masonry},
        {"306efcb5fd49271fa255798b5c88a3db8d18de613abd3ef81371840b580333db",Stuff::Masonry},
        {"409aff0f9d06702a27aa9d014a75b517f26c03b1e9379afc801db459f86302fb",Stuff::Masonry},
        {"459802bd01107f25e70db307335e6f3d3367bb8ef8e5f0eb40e03434853bca49",Stuff::Masonry},
        {"4d49a373b3cd6b1fff036577def101d60fed2da286420cf83d4ee155b90c29d0",Stuff::Masonry},
        {"57d5333c9ac3b3782378827123b2ee0aed001373bf0c4e7ccfcaa188ccf70a03",Stuff::Masonry},
        {"5a92504e3314b1c39012be3bbdaf17d5edd155224219b54c94c9246b318a88dd",Stuff::Masonry},
        {"6bcf910433821019dde1e08940415cfc86522547b2cafad5d688d096b251c428",Stuff::Masonry},
        {"6bf41be862373770c675c90fe65e69fedbf9ef76a7c9344af23f87fff10ba368",Stuff::Masonry},
        {"941a317f12de2ccde51e90632d414da825106fa98747248867ceb5d1820c4f01",Stuff::Masonry},
        {"a60ed3262cc104800c6703f1c3a0bb7559b3ce913b7dbb9ad0c2a6a4fa2ebe8d",Stuff::Masonry},
        {"ace837aad928e499f46d58b0aea2797cfb65297a189e3000d94762a9c8fd6f2c",Stuff::Masonry},
        {"e114261d8a10cd8c78b94e2f76264e994c9c0ac139199228dcf2f0d6538293c8",Stuff::Masonry},
        {"e46631186c11e2734a2a011a63ce9e46b130c53c328b9ee73768559fdabbf2ab",Stuff::Masonry},
        {"f6d307b2e5b8b67cc50257e4bc6b86f500a647f04c85eca9ec6faf96b96f7b94",Stuff::Masonry},
        {"ff1dc161d8110400964f9559cbbb815cb49129ecd9447c61e2b2dd6c7b77ed7a",Stuff::Masonry},
        {"3560ff2c97323750adea0088485d3c15e6237cfd677941f1981e8429d0368263",Stuff::Rock},
        {"637e986af158a334db093c1fc43ca8da98e159270b8ce063cf32aeee7e3c47f9",Stuff::Rock},
        {"659b6570c062e205c9c226e314b4084205b85005b28a63e38a65d370587db038",Stuff::Rock},
        {"05e4e14549177c0b8d78812a0c07b078f30d2c4e61e30919ac0b0edb611c3f83",Stuff::Wood},
        {"9e918949b62b8bae08253ebc228b4509bb9c7650019d101fb74436d6d24f4c5b",Stuff::Wood},
        {"a5b94a6614255c62d694b45e10c33815239a4b0f7fefe05c95a7fcf5714b586b",Stuff::Wood},
        {"b9b4aa4fbc3d8658df7766bd8448217999b9f4d00ab8875e64c913b76b634671",Stuff::Wood},
        {"cf930371301ead66caf0e9634e31e15a578436973e7b5e07087228946fad4fb9",Stuff::Wood},
        {"d485bcc6a5a3bf54278c2f15980bfab6e09d83bbc7e1d4640c1a382f65c8ed18",Stuff::Wood},
        {"24412535f002fa8a75f0c6c5cf7d72d4610884ece00b9e5b86ae22fdfc9d0603",Stuff::Plaster},
        {"548020ef6bd8796eb216d4dc0e5143a678c16eb1c4a221d74298bf70237a82ed",Stuff::Plaster},
        {"aed739d94f75463cec7ff73e60189d6ea8006b25a83b955f1653d946bdd062f4",Stuff::Plaster},
        // Sweden
        {"393133d10f1d4bc841a3037a614de36d93d8cb9ba19426d53c33302adad53ba3",Stuff::Plain},
        {"44a228bbf223edaaeaa97a89a3d86cdd66108cffc43fe30b4be3d76e501aef46",Stuff::Plain},
        {"778e1efcd4439b1eb480f01ccfe16762e2c404d4ad39c06acccff9bc93ab5629",Stuff::Plain},
        {"60ef51432cf339ecc277b2d265f83bea5fc3c4545e5544de966bc7b3815a03a8",Stuff::Snow},
        {"8cb3e56d797009ed673de6fc6305690eb2cd0eefec7526f2af2d1f716843ee09",Stuff::Snow},
        {"9ce5babb232c14809db00109efef8ac000ce8ac7f8cc3527fb0bbb198b4d2d61",Stuff::Snow},
        {"c52b558d6d6ffdc38eb7105b52c67a662a618a3b96300b0f517712cee3fd80a0",Stuff::Snow},
        {"4cd08f29b3c4a001793b2de79c8ab7f9e14d58b44f866b9001f3f7982ae3cf57",Stuff::Ice},
        {"50255b0e5784752b538d424eb577ba577a13fad23e502a9b6b488b57e9ffa6f4",Stuff::Ice},
        {"7139d1c5ffd401af361d308a9ca6d73731912d087388c16d38e8dcb8f5cbd4b4",Stuff::Ice},
        {"a4715c16368cf525187bec212ed06a3caefbeee3899a0f1ac9b51b398a59c997",Stuff::Ice},
        {"16e416260a6ab5cacdac75b7641db44936b4e1b60944cdeb04590895ae2a8e5f",Stuff::Paving},
        {"0b1e92097b475e0a1d3f95551752f55e2061ba41aa1487ae135d33b6bea25ab6",Stuff::Masonry},
        {"197c6e55206f0994482429cac116a99a09504b9869c2f79e79748538b868bb84",Stuff::Masonry},
        {"4d0dcec66be610f336b95aaec265a817d88bf10c7842a79ea15e961366e7fad8",Stuff::Masonry},
        {"5e9b155e9ce08abde0fc9ee5fe7c2153b1865299489dc1d927bf3f91ab71e19d",Stuff::Masonry},
        {"74d30a6de5f8ed0838166f9bf3df68b94077a4f302cb4ad0ec8a07cb0d989c91",Stuff::Masonry},
        {"76c87c74ae4b2cf65d334362223b1dcf8bd350a7b031f3a9262cae77551bf917",Stuff::Masonry},
        {"8cd65702250b11c6fad55f79feccf74540bf2b7264af53d3acb1fb6c99341938",Stuff::Masonry},
        {"a644fd5a38839354b1510fa0aff7368d66795454ca6b864b4371bf4effb5c36a",Stuff::Masonry},
        {"b042448eae39e59e406f6fa905d3eb303611ae513b729e2b56b0b1437d543545",Stuff::Masonry},
        {"ba8f251f724eca6d08908c0d79b59a193a40b1e59dcd2f7359f1ea5fbae8c936",Stuff::Masonry},
        {"dcb0de49d650739cc8292a777b3a92e213bb71846c3ef98be4171bf25e2a9bc8",Stuff::Masonry},
        {"f810d261058e15fe86d5b7885a124dc07a09b125f000d0900e18e539f7fec250",Stuff::Masonry},
        {"fda2e268666926c9a9dedc1af53d4b75f3e6b829ea380d08a0dda841b47f42ad",Stuff::Masonry},
        {"46c100a7a5508ab9166011cf32cebcba407117c19f061cbaaf2bc6d3aceff943",Stuff::Rock},
        {"5b9f017f68b9af8904030a110f79d903dc2ad09fe15c38bdc85c11dcd231b31c",Stuff::Rock},
        {"619b6894d969c1f5e5f16bfac645b20764e56dacb24ae141e071f4b823d48225",Stuff::Rock},
        {"8680f1f2013b932039561ba0e08ad98b456064ed3f1e599d71c64dd8083f5f69",Stuff::Rock},
        {"8b000173c0b75489f190584fecb8cac021aba72ddbd22dbd2342c27fd10d6456",Stuff::Rock},
        {"8e09e2a85861e87a27e92a9366a72c78428fa7b721722a24c46dc7e7d94d2ca6",Stuff::Rock},
        {"df001dc7226324955d3bf3b30a9cb7ed76ca71c39ffc3daf636f67818f8d0ee8",Stuff::Rock},
        {"00de3b0247e66bbf624ba42a10e97011c0c44c1cf907633b2e427800ff5f4865",Stuff::Wood},
        {"273845bc535ccbc95d30d28663ce519e78acb77b264c45de4580f561e8152074",Stuff::Wood},
        {"39617670671e85d5e9ee95149c440979ce15d667a905abe2b7084d2197ab78c6",Stuff::Wood},
        {"43e8363a155a61b56bbb6b8e72491c7e7ac2a458aff1c40d9a6665d66245dd17",Stuff::Wood},
        {"4ffe9574bccb0aa28a4e2ae6f92ba97c05c95467e25e750356bbb1d68ab7ca4e",Stuff::Wood},
        {"601b2ea25ceb82231efa662d953879282d77a57829986adef183e71c55802ea1",Stuff::Wood},
        {"99965b76e66c57d88c50321327e185760ed997a7e6ab53c26e2cad324f564b80",Stuff::Wood},
        {"baedb4b57fc689592011098393670022a250a15ba504d3ba8cf9795024b688da",Stuff::Wood},
        {"be055fc5511f486dfabca174374ef482d8a3ab206f49376f61f38829a7140aea",Stuff::Wood},
        {"2c120bbbace8424b9351ccb43211e8608f4674c4fc0bbd28c261c8ad0b94f454",Stuff::Plaster},
        {"74125e6d480541591a0ade695f248e768971c98597d88e055ca75e1d2fa6defa",Stuff::Plaster},
        {"81184e909e144426e197563857b49da413fb79d3db61b1cc90e847728d08ae96",Stuff::Plaster},
        {"b67fc9b5c248b8ee6d49c12580143e32ae06d9909cca6f2686c2f9185e0310c6",Stuff::Plaster},
        {"c72b7182868b2be60f65af24fedfe4d768738abfcc7f489d7347f52b534fc3f2",Stuff::Plaster},
        // China
        {"1fe0427a357fb9fb1f654768b935752fb307b4f6deff43c856ee7aa9391a1e97",Stuff::Plain},
        {"b83917fbdf4d1d6f4c12d4029e52eec879897bfb6679966619c263bafbe7307f",Stuff::Plain},
        {"372eaaf0d39a7f8dba7fc9930bef7055a2782c849425c7aecba5b61eed6b7c7b",Stuff::Gravel},
        {"4ed280171654c6ce1649edb86966380fc58d85816c2d279725d504a0da49ff4d",Stuff::Gravel},
        {"821762de6499091faf4d833ac81163e4e9ef62a520172e18aad717c0dfff551b",Stuff::Gravel},
        {"999c509f926b9f958879f4df51b1514583830b4521348a80c6939937f70aef65",Stuff::Gravel},
        {"add681d4dcc52814d8e0e5554d8cfdf04e9667ac6aa8142b6cd1edd596bb3a30",Stuff::Gravel},
        {"b94e2d77bde983805adc137704a16b7a96dacf8fcc37c291776f787d56fa9070",Stuff::Gravel},
        {"0a4db8e83e5a0903891a9e9d959790824a14e55303c4971084ecbcd522d04e2c",Stuff::Paving},
        {"26917d2e95e12d6203227c7f18d00a4f2c247b61104a666ecc69e41208d963dc",Stuff::Paving},
        {"4c2873406e34cb4428bab6c41d8c1cd20db45e76eea4f6de4338058c0c5c642d",Stuff::Paving},
        {"903fe219c7f9be5d98537c8f322342a302f4a14a7ab22d39b926651c8f0ea1b2",Stuff::Paving},
        {"abde1ac5ecdbc910585e5d832504214ed9001faadfbb101dc38e033c2c9ae13c",Stuff::Paving},
        {"d2757312c4287cd18fb09271f17c942be1db49e03f16ccfa0251ab0ab438597b",Stuff::Paving},
        {"6607bbebba93d1d8f89b368b4f49b3c1e2e76ca86979fde291f68d9f308f4738",Stuff::Masonry},
        {"ec2f1cddeb2965b23ee54e392144fb421e5a2a1379db008f0c3b4de9ff4e2dc8",Stuff::Masonry},
        {"66e364f85763f90d265668b4df6a8014f2373b47f95ef4fbdd4261f3af1fe214",Stuff::Sandstone},
        {"c1c8df4c99c62c67d9130e1466f729c40165e32d76302424efc5ee7dcb04bb0a",Stuff::Sandstone},
        {"84f2886c728ef2ac007ece40ee0f4560da9b959ef67297ea6774044632e6d080",Stuff::Wood},
        {"19203d4c0cab24a459350e0194965e22edae1a617a0516c17b0948cb47d59fce",Stuff::Plaster},
        {"5cb192f89761d1ef6bef65f28b71f93c866c25eb695e33596742c732a8307474",Stuff::Plaster},
        {"ad0202eafcf78b5a03e435b941d68af9febe2e838e1bef33f7ca6c9e4c7c82e8",Stuff::Plaster},
        // Canada
        {"471632afe1138fa91ad1af2a57df0271e27f978a99c0ce561f7baef7b5c350ec",Stuff::Plain},
        {"8395df6e1d1435aa60319b4c56c032b311bfd9cff2ca38f02f61530688309459",Stuff::Plain},
        {"2cb79c2fbbc06776162daef0b23520bc4ca97e77eccbb92f338f32c1b2110fe4",Stuff::Asphalt},
        {"559a342ca00905210d1e3df20d45add713e3a5d40d939c243fa4d233f882cc3b",Stuff::Asphalt},
        {"5c1a01447536ee99823caa6fac1379c70d6f0ba28b272ecf2d36d2d4e189f168",Stuff::Asphalt},
        {"d2480c1ca28f00f6110b02f17037d2a08aa86bbd567ad4858fd818c8a80c2f35",Stuff::Asphalt},
        {"fc3dcbcf4db200f4fe52889be7dae0e7138bf624285d74908ac63144b1196e7b",Stuff::Asphalt},
        {"066fa19b23b2b5a24199de15b2fa036bc33027c658359ff365678ffc8f38a8af",Stuff::Dirt},
        {"6efbeb2c94ebc8f421ebb823da630c4808cd019cb2e571772c38f4b33c979e6a",Stuff::Dirt},
        {"31ca088f00d0f9627165fe1878dd4bb4adae99a1c204b3e1b62277becae2d473",Stuff::Grass},
        {"00293f8613a74b324541e4962adc7c1766bd50485519e795fa15fffe0c004e73",Stuff::Masonry},
        {"0ce5f120c58f8f1f0099c0e16ab7fdbea146e33ad2c26616d901dfe67145209a",Stuff::Masonry},
        {"12d7d6497d023580ebe09d850070526c03f981efa0ab8e5147fd2e586c0236d4",Stuff::Masonry},
        {"12e0397cfd84188fe9673073fed9fdd28990ccd57237aba9545f81ecf77892e2",Stuff::Masonry},
        {"29e93af93852a54e169780a48e14c62ced23c41a0acacc7bda9a6f5a1773a869",Stuff::Masonry},
        {"3783253c08c05de8f1f31dd0abbaf2a078de19188bec03eeffa8bff2344bb560",Stuff::Masonry},
        {"42e3b1978d20c84d295f1e6b5ff06453f612c3387c56c4b7cc5851dc18a6bc6c",Stuff::Masonry},
        {"4cce354d279e9eab3eab1374e2b9d1ca14e07805b26f475206dcf451c679f464",Stuff::Masonry},
        {"65ce1041617991ba5ba85e788a4994d98b907bca7b41c7128f71c29ec3204661",Stuff::Masonry},
        {"7e5f4a7d927090899285d8429fd1bf8860eaf8b224217327f7a47e1955a45e08",Stuff::Masonry},
        {"7ee797568fc76789c025e9bdebbc01f1259223738a8b94282a1cc0847c9188e5",Stuff::Masonry},
        {"a0546de9be89df1087e72ad9dea8356df532676b515a4d0710de52885d3c4eff",Stuff::Masonry},
        {"aca7fddfd5654970d7ecfbdf1a69e686ee509882d37fea0d949d9bfd889a0546",Stuff::Masonry},
        {"c9514f62f72276d6691f6e2b756cf7346e5fbec272e6efe78eb929dac9933bc8",Stuff::Masonry},
        {"cd570c47eeb859427d9011380ea229a82620dc50b8c50b4bcdc16be2701e87a4",Stuff::Masonry},
        {"dc11f12bf60d24ebaca50bb0c4074d76c764cb6cff12e0309f9998678b51f114",Stuff::Masonry},
        {"dda20526dae1b331bcc54922c930a5948fc2b4b900561664f70a2dfbcc50488f",Stuff::Masonry},
        {"158f1332bcc6d2875b1d65415ce5a9507ce7413698a1558c077e68a67964cefc",Stuff::Rock},
        {"e4b3502f9937f0ce4c892cfcc08b68babfb1125c520c7aab7705e85d9ee22755",Stuff::Rock},
        {"178db0794e26f2b9f8ff161c2c3eeb0e8ed441c313e87f0bbd4d3328fb78b7ba",Stuff::Wood},
        {"24f17a249b01763009a438283b1cb02085c89372eee8a3fe9941297d3ff9071b",Stuff::Wood},
        {"2a26005d582dd7c34f65800f3cf8f310176f89c773471240cf91df996157505b",Stuff::Wood},
        {"3be1d040ee627058c1e801ef793ab9951dec65b086a5a2c6e89a2a3e361cf154",Stuff::Wood},
        {"4257a187919f9ba052bd02316941048e5779395ac3a3441823fad2d9626a5f0c",Stuff::Wood},
        {"5a10f57356ecec41fb77bb2da13988e6db590b7ce5fbdafe8ed8b9b1268c1bde",Stuff::Wood},
        {"5af5d14537a68a8d6ed0f8e3e2eb3b8062375616dee8417bd32a21fc0ba8cf5b",Stuff::Wood},
        {"63d8d3dac416eff9780be8e147adace284ed6e8ff19e5a6977956d112be1706a",Stuff::Wood},
        {"6b15a97d0dcaef278972827f7cab831042c028ce456dc2a0701d8dae7eebda90",Stuff::Wood},
        {"715aa877dd14ca72d88e5abd799aca7db8b3785dc7e3799bf534d2ea186eaca3",Stuff::Wood},
        {"838b5930ed86c4e03f92c6880d28124073484252b3477915cd37bd6cc29af7ca",Stuff::Wood},
        {"863d3a0a9e3431f5657e9d385d0b6d489b9ed78cdbfeef20759ea728cc35eb6c",Stuff::Wood},
        {"8c6be20bad34fc6e46e2603be60e29b4443ae19035a8bb27d96b62536ebce1a7",Stuff::Wood},
        {"938223b4274c11e9f6baf5c3cb30fe47cadfa6c5c1d7bcbef8bc129317128a03",Stuff::Wood},
        {"97791323ed2e766d0644408a4cd4ffb8a6d32a7541dbb7fd034e7c2d0f3294e6",Stuff::Wood},
        {"9d2cb687fb8877ec49e3d54ef5257b2d84cd5486a3d647d29f7b67aa56c39597",Stuff::Wood},
        {"9e4a4180bd2a3c37d328c88e30b1f92b60e14112124e12fda93ec1851343c19b",Stuff::Wood},
        {"a318d8031583cbbeec73742e14edf34a35c1fa4e8ab58e58ba47a923bbf10828",Stuff::Wood},
        {"a3715b908613c09dd1b54fb60f7418c99986a1018c418fba574e9594988d84ad",Stuff::Wood},
        {"b92d285212d663dba13493936c701eb4fb44f7b59c1231f2a80eb5a1e8222409",Stuff::Wood},
        {"c4991f425870e55dde6624b561b7d0e70837747c3a5294ec4da5a05135e066e9",Stuff::Wood},
        {"cbb836ed6680c364e8ab11cc40b38420f4898386b81ce7a427bfd0067f976148",Stuff::Wood},
        {"ccbfb36619de269003279c6d7f7aaabd27e41ca4bcb4437b19df070f37679822",Stuff::Wood},
        {"ceda69359d91580239b95526aa96da2a70b82551433d89e64d72530ac54d292a",Stuff::Wood},
        {"dfacadbe781986d7f92fe9d87f41c637a8985af1b290ada8ea42101997bad86f",Stuff::Wood},
        {"f5ca91ff0afcfd6ea28422371b800a356c3cff6584889154b6a158c4fe9961ba",Stuff::Wood},
        {"08f7e7173677e93f2d96093cf024c9627da6083328ae148c7e12e43d07060a67",Stuff::Plaster},
        {"12878eb6b12eb94f1f2f18a403459558ceceb9febdbb6b340035d66ecdfd56fd",Stuff::Plaster},
        {"1d032442639bac3fb76dd3a281dbac67e2addeb15e8f0c55411368f6c72909bc",Stuff::Plaster},
        {"1f2803c15502d879492cadb782125133a82655d371ef3588dcabb432f6f9c8a1",Stuff::Plaster},
        {"3ce7f766a6a00ac2075087e1e55247ad6d3c075f35c6004790abb1a16bd5f56d",Stuff::Plaster},
        {"52364e4a0321fc08294a1887b71c2deb50e21699fda6c4a6b31dafe5a9c6d71f",Stuff::Plaster},
        {"556d414fae485d04b619633c7d0c94471d6e6c17912db05fab58adacc19d5aab",Stuff::Plaster},
        {"57424742fb133919122e7784f8122c544f21f1fa3a0a86ae7b7ca6563c6f9b30",Stuff::Plaster},
        {"a7cf506ba95710aa5fdfadc98cc9b581840e6679c012f2f3fc35f304f83e7cd7",Stuff::Plaster},
        {"b2bbf008baaeb277596b00f1cd71d6b823ea5bb8c3b382c9da65774e41272057",Stuff::Plaster},
        {"c48b24bc5af005ba6b3da1049bc388f1eee15255ce164c8e30ce91a8dc3d1ecb",Stuff::Plaster},
        {"d0886e96df3c475b5db58ed20aa59b624b1fc190402bc9c3ea2bec29fdaf57e4",Stuff::Plaster},
        // Italy
        {"1e099607618180acc9893dd118638898cb943043ab26669fa4e00b9429304826",Stuff::Plain},
        {"2c1db04db071f3b1d9583c7ffb3693c97a1498f81a7a9051fd17dd7dc030aa8d",Stuff::Plain},
        {"2d1dae95e24a10bfb5682661de096b3be60d809957061112f0715bb964ed00a6",Stuff::Plain},
        {"3a559ccceee421a0571587be7573b49c4089e16dbbc766990d45e6cc3d119b4b",Stuff::Plain},
        {"3df51aec244af3284f2b5ce0f2fd8412ea4e319788bde99bbf7a2ec100b0ff94",Stuff::Plain},
        {"5369dafaa9ea6235d34c695214b5ae79e3d825d1802d29552b9563f42b7cf8d5",Stuff::Plain},
        {"776e71d42efd9f4aeb1abea309f747d538d2a3b954228e2398f52428259aa285",Stuff::Plain},
        {"eeace44b9a8d3d52d54c50b4caf6cf7ee08a9fd9cac359a00b2322d230f4e276",Stuff::Plain},
        {"275b1d1e49f44892e592a1171f30543859d711a1b296b01c5858bf1cb9070eb1",Stuff::Dirt},
        {"382ae7f21ae99982af0796d138e4c448feb7fb9ec26c1c76cb925225056bc799",Stuff::Dirt},
        {"c871c21f8800474897b6806c008b3125d685df639723833cf8027079a78fd377",Stuff::Dirt},
        {"ea6bdbefb88f91bf020b4778a6ae2606f1c01a617b359aec352aeb9a95094bfa",Stuff::Dirt},
        {"2b5310bac04887c035053a7a86b21981fcba2981d7c54e2aac4fc400da16c236",Stuff::Paving},
        {"d892f3200f5e19e58a5e313e733e3d1fb221df4ee50a9d41ee5a9282558e4194",Stuff::Paving},
        {"0d32066c4a4433769f3529d36adebbe12c21b4cfcaf3ce9fc6f9010325efde0d",Stuff::Masonry},
        {"1266e663eedb0506761d34b6d80f0804c512925ccc9dcef9d9fab37a6378f416",Stuff::Masonry},
        {"15718e6762c15404b87cd37fe5ceab6a6b620fe4430d5dac20ee7f655607ba29",Stuff::Masonry},
        {"18d9dac25102e99a3ff17b68d6a850dd6f0b3729ec1412fe900762c39c44996a",Stuff::Masonry},
        {"19fe59c07a43e7610a897c4476a8b0045ddcc743f030a40b38b1222ee43bb9e7",Stuff::Masonry},
        {"222e29e8afd11b21529b72d03e3987ed6a0d466a3c95c6590ab423174ec9d0f9",Stuff::Masonry},
        {"2adf1c259cc495da6cd2ddc8680ce8ba5f1d764905b4e3864e5df347c9eb8e91",Stuff::Masonry},
        {"391973240ae3799abe42c689515938fdb19868f158d1424c2058198a506245c9",Stuff::Masonry},
        {"58ab88517a55cdfe982a1e89c964622bdc56b5b8c9ab87e53a93ee4acfd34f4d",Stuff::Masonry},
        {"83657cd35239708aa48abfee9f3c20f6231960187fd460a096ddb567cd364196",Stuff::Masonry},
        {"b7e19d2fcc53495f506e63f4cd48892702b9560221eaf56e023d2bf514b54283",Stuff::Masonry},
        {"c4b937dac2c1622693e8b3add33d1bd22ed9420bff5e3c26fa9dd4cb2100e70e",Stuff::Masonry},
        {"d68f4292c3bda77d08859e7a2b36471a9f56dad7d0de1d872f4663aeb694385c",Stuff::Masonry},
        {"db826f499ff34df66b6e4166d7419ccae35649ea9e97d2d6b4979ba8067eabee",Stuff::Masonry},
        {"e2747a292270fd3d6be6392c889b09e92a5f51dea1353aaff95d48666b7340a8",Stuff::Masonry},
        {"e74cc85f170abdeb4e0499ce92f94cbab9182842dfce668e037a1b4127e14d77",Stuff::Wood},
        {"056eb086d65cd588fdae034f80a5424a505247cdc3f550ad2d116aba6dd07438",Stuff::Plaster},
        {"1d15e6d84ae4161f7da046c4d963e7e221ea6b19c531a82afaf8980ada989efa",Stuff::Plaster},
        {"1fedf555bccf9af53b9188b9e88208927b46ed0550cdd96ca640aff69d8a8375",Stuff::Plaster},
        {"20ee0a127f936a2bdcf143d70745706f919d78c6883d96adefd82c5e8223efec",Stuff::Plaster},
        {"20f62b4d15b92824106eba1f9c8ab97a94d9874ee9997cfeb3fcdb6e14c850b7",Stuff::Plaster},
        {"2d216cd161a665edda9f4a661ab245d40fa4f8b878c5f4e147e04e02192f713b",Stuff::Plaster},
        {"5ecfce717840b29b9ac345ab80caeacf5911f903d047f06f03a3636ef624e391",Stuff::Plaster},
        {"6779d608d2450b265d85b02ee6f23b6b1e7ba9061b585f15dc8a077ceaba78e3",Stuff::Plaster},
        {"6cd40fa0322ae534735afed40ce714aaeb5faeffcf603509394ce5e287c1c21d",Stuff::Plaster},
        {"a1ecb8d3a25c7d9969e74906eb44d36d7dc5f0224c314ceb5cf90c67b61b7733",Stuff::Plaster},
        {"a33ea823386f5deb21017714bdec84020a3d20ebac71b59178a11698ee39e346",Stuff::Plaster},
        {"b23d62466dd60590ec80f8239aca5089243e34b1a116b5cdb94148172bf5a145",Stuff::Plaster},
        {"b4a684acf7b2e1c84dab9af52d1a4f95f1cceff9f76551b7ad98357f95e0e191",Stuff::Plaster},
        {"ba3032b59b2c7d906687cd4b187ba98e7004a4b303abf55fcc106f739e5ba504",Stuff::Plaster},
        {"c31fd6c2b89de85d4e6931850e6c140eaac68a3a10bd3e24bf6d302b170a7535",Stuff::Plaster},
        {"cac2a836e2da0386d858f99e34eb7cde82dfaced1e226a2b4feffdd5f970138f",Stuff::Plaster},
        {"de3a0590630bc665c251889ca75c31a3ec6487ea2a9a5cac5bbb21aca5174de0",Stuff::Plaster},
        {"e053831f6d54ca64328187c5c2019d6840a9f288998854ffd3471b18ad35e84c",Stuff::Plaster},
        {"e8b715192127c988da9ff481192f962358363dcbe100339b8b550e03e442f9c7",Stuff::Plaster},
        // Arizona
        {"1c842a86406d8b15869a8d7a0924dfa5d78ab6de5e3864ac33d8dec9ae71e33a",Stuff::Plain},
        {"357723ad60cd3cc9156dec2b52bf3177234cfd9ee41dd42d12c2db8eb0983d6a",Stuff::Plain},
        {"5a6d9039345b1de2217bab9cf6d149d42a896d40f04b8cc72e4656e2a43a08ed",Stuff::Plain},
        {"6aa1631e79da99ed2d387437bc5a873e10b6fbd3d9fc9fb69a21e1f24e8ac2dc",Stuff::Plain},
        {"7ea586ff03995f03afa5510a8f1dbf7893f399b35ed1a97dfebb08edd72784d3",Stuff::Plain},
        {"c006e446d4e843871af5dfea4981d5a57e18b927f4cf3341717125899055b588",Stuff::Plain},
        {"c77cc143fc32736d1add77eb72618690bdafdab8997af98300c40c5e4efc136c",Stuff::Plain},
        {"fe2765b23b63bc78e1475ab33e655578bc0d14212f60e9279e11970de8e55bd1",Stuff::Plain},
        {"8be9c5dcc971571feb93dd8ae7343955d5b47e3e7e910498e0bc35ed7d846c61",Stuff::Dirt},
        {"257d96313502ef13cb8d5ec4d3b4d2510ba7a3d0dedcb82ee4bfa9ef84eb358e",Stuff::Sand},
        {"3695a33341f8f8b5b0bd8acaed325e9413479ac5e66502d0498de586c0d3c1fc",Stuff::Sand},
        {"6e54964e487e53bddaa0175cca05172fd70a672a1f570a35177891467cf88ae4",Stuff::Sand},
        {"b118b0a972683c24781aa85f6500631e5c87f28f162628830fd5afd9d9b5eb49",Stuff::Sand},
        {"bec8ca70126c9f3324e47931e1aea4a63f7cd4a3812eda36a403dabb34aa47c3",Stuff::Sand},
        {"d0dd249c53e185cd2a9874e2a18352d427b30c9f6389f4429f9cf55717f93e7c",Stuff::Sand},
        {"9c0b965ad6aafed04e621f8c39579610c41f974ac5e7b7b6278e2f76f5d01aab",Stuff::Rock},
        {"b2b035fadca15541cf6a97d79f3ae46f0a2b7d496d37d8de2405317ee033edc8",Stuff::Rock},
        {"179818a20a713c95a1636353550143b425de424359006010be8713b79da720fb",Stuff::Sandstone},
        {"1ba6192d082796922053e61831b9f31bb783a1a602ecefcba4d6efcfbd49d28f",Stuff::Sandstone},
        {"227295f25955baddd2698bf3b0147c90cf110a134fe114fa406c215bf11be536",Stuff::Sandstone},
        {"2a6ec6a99a2d84b05fe39426ca20b0bb7a842acf2e596728daa0e595b691b725",Stuff::Sandstone},
        {"30ecfb6a2356f6db1da247179c8ba9017375abb5f6ca8b2d67768743ae5140fc",Stuff::Sandstone},
        {"4353c1c1406481ebca93e2092af18d392ee86c366dfa2b59cda1d25b9ba37cd4",Stuff::Sandstone},
        {"43c09bbe9c2f194b089027928f109e9e4d9fe5d11838b3a318af9ad052bdaa37",Stuff::Sandstone},
        {"44e674c2f9eb0d46b87fd5f5832006145c51bd7dc95fceca7c94bebc62032ede",Stuff::Sandstone},
        {"46b5a0ed053647dbdc3be708ef00eb5b4ff9f400ff831232beece03a7ca532ae",Stuff::Sandstone},
        {"49abdaa56e9433d206adc65f66daeaf31e2b0ed5f560e3cd6d3916122846c945",Stuff::Sandstone},
        {"50aa591b59cc6954fe79c3acc6e29e9bb281b0ca67dead0cc89bba910c0df38f",Stuff::Sandstone},
        {"61852eed0e6775355a4a337f28f74d352ffe1be269ecff3c35511eb648e46366",Stuff::Sandstone},
        {"69486635b38836a98983c84fe599464446f795fb7028336f6c9b4e7b5846cc30",Stuff::Sandstone},
        {"6ce95e7ee6afdf6b74ed92627e1a6fb8a106ffdac891e81491b6ec4ad2eae867",Stuff::Sandstone},
        {"774d6cb629cebd8481dd10299d0216ce8520fe541d9a739f03ac1e69bd971887",Stuff::Sandstone},
        {"7a01bab2ed280579025dba5ed2e5fbc54448073abac0d73215347adb74a36aae",Stuff::Sandstone},
        {"8cd57e498686bcadeb0d989a484748b10f8c7316ecf755e0576aaec004a85da8",Stuff::Sandstone},
        {"94ccfd2eb9e8f4478685af1466f5bfc2f24a5392deed3d90dea55e3f110ac403",Stuff::Sandstone},
        {"c40ecb99578cfc3eaf350f9319cf8c1900414b41c783aee67d05001008dbdc33",Stuff::Sandstone},
        {"ce87abbd03df9e0df4a9604f14170f309d5f765f32d0183d67f554b0bdd28dca",Stuff::Sandstone},
        {"cf8450adc20cfd563ce803a05ca10e9b08868214a5a41a7a0fde670841418873",Stuff::Sandstone},
        {"d46bdf699a96938d93913d604748443bd0df15f20bfdedf354076ca1bfd42770",Stuff::Sandstone},
        {"ea043ce9c272758a7b3923434e5a1b407bae09f49107917bae1ae83949cd913c",Stuff::Sandstone},
        {"ef178622f18c7185d0eb9631c63c36f7379d0420c6baf39f8e5dc560eafc757a",Stuff::Sandstone},
        {"0a6acc4f7b39b4ca713a7e6550be30ff7098aed4bab37ffda96e3940c2f66b8b",Stuff::Wood},
        {"dfe9003f8356d0daeb77a3f1379bf320a56cb5d293b94b0491e90fcde1999a58",Stuff::Wood},
        {"e68c95e56e421498992551d5a935c7e410324316ac2f7527da13edd853bd4a85",Stuff::Wood},
        {"e9a73b43220477c0c8335dbd5b9c0fb38075d3074f3d7eb92c5f9a7cd6891895",Stuff::Wood},
        // The stadium
        {"089795f19a81066348355d07956d8b00e7b6f7ea6c3f2daa3fa4228cf6999a31",Stuff::Plain},
        {"0c0774430ca1bfd6e7dae29b1c92a02aaa1ebe5d3937eefc7eeb12030346ba27",Stuff::Plain},
        {"215237c3ae12c288a7b3c6db205344c672fb615bc5d1ce7868e009fdde6d1267",Stuff::Plain},
        {"3cf556f15216b4c4458875c8b66ba7e5cbfa1c648e4f6123761a7d70028a4e4f",Stuff::Plain},
        {"3e9b7f1857b260bafb2a6bb050877b37c2c47eb24e947db506785695648ec4ec",Stuff::Plain},
        {"57b0c5b77ac0e56bd7b165e2e47907615a2d0bfd0376c5cc126a2f07b1464ec6",Stuff::Plain},
        {"5a0fad6f1a8ae5ab2563590f43823d6c52530c9cd544b638cea35bb6e5bde1d4",Stuff::Plain},
        {"6967864b5bf3c21765b6cf6ac219a234fe4c1ac8da04f6d8dc780059123e4083",Stuff::Plain},
        {"70262ef748c2118ebe929f7ae912ea684854b93fdf9d7d98bd7ef4a883138fb4",Stuff::Plain},
        {"94cb94af9981134e2b3303a81fc703ca5362ee2ccc3d789a0e8b79f7c389d30f",Stuff::Plain},
        {"a8806ac43f934de710a7eb8ec3ff22910eac5c3d7da97bff4c6f5c418aef462c",Stuff::Plain},
        {"a983a3f95409109f231b144ed39d23d161ccfbea3022a7b2c1b2364eec29a104",Stuff::Plain},
        {"caa3653c87bff8186093e2cd3aa473472920c18aef6c9743fd451d716c1eabf1",Stuff::Plain},
        {"22ebfd5a121b376b5972ec8097f0986e603729f9bc83981ff8ddd6dfbdf85c29",Stuff::Asphalt},
        {"aa1194873f9dbdd50a289c017a39fccb204b39f762a3edc20b2e894a2b5eb8ea",Stuff::Asphalt},
        {"b2707a268ee772c6f80dcc11efe32815cbdc3526fc29089182bc36d26f5cb5dd",Stuff::Dirt},
        {"c77277efc331123d542b1d8a2cfe2952f88c9eae8eb841cdefd19933d0475450",Stuff::Dirt},
        {"2ebc3756454e0609c05d4a8d7ea5ae3f6fa9ae8744d4ffd13511a0c00f55fd6d",Stuff::Wood},
        {"a68c72fc2216cc22b98854c9d4aa1b8d20f075e25dd34a7b2bb834fa335b2112",Stuff::Wood},
    };
    auto it=known.find(digest.UTF8String?:"");
    return it==known.end()?std::nullopt:std::optional(it->second);
}

static Stuff rallyStuff(int track,NSString *digest,bool ground) {
    if(const auto known=knownStuff(digest))return *known;
    if(track==2)switch(chinaRole(digest)){
        case ChinaRole::Road:return Stuff::Gravel;
        case ChinaRole::Limestone:return ground?Stuff::Paving:Stuff::Masonry;
        case ChinaRole::Cliff:return Stuff::Rock;
        case ChinaRole::Brick:case ChinaRole::Wall:return Stuff::Masonry;
        case ChinaRole::Timber:return Stuff::Wood;
        default:return ground?Stuff::Gravel:Stuff::Plain;
    }
    // Wales, Sweden, China, Canada, Italy, Arizona, the stadium.
    static const Stuff grounds[]={Stuff::Heath,Stuff::Snow,Stuff::Gravel,Stuff::Grass,Stuff::Dirt,Stuff::Sand,Stuff::Dirt};
    static const Stuff walls[]={Stuff::Plaster,Stuff::Plaster,Stuff::Plain,Stuff::Plaster,Stuff::Plaster,Stuff::Plain,Stuff::Plain};
    return ground?grounds[track]:walls[track];
}

// Matches the structure of the same name in World.metal.
struct RallySurface { float4 first,second,sun,rules,map,heights; };
struct RallyGrain { RallySurface look;Stuff stuff=Stuff::Plain;id<MTLTexture> one=nil,two=nil,above=nil; };

static float4 grainValues(const StuffLook &look) {return (float4){1/look.tile,look.relief,look.contrast,look.gloss};}

// Gives every solid surface of the course its grain. Batches keep a number.
static std::vector<RallyGrain> rallyGrains(int track,NSDictionary *scene,std::vector<Batch> &batches,MTKTextureLoader *loader) {
    std::vector<RallyGrain> grains;
    if(track<0 || track>6)return grains;
    NSArray *pictures=scene[@"textures"];
    // Plants grow into nearly everything, and in Sweden there is snow on it.
    const Stuff covers=track==1?Stuff::Snow:track==0?Stuff::Heath:Stuff::Grass;
    const auto cover=stuffLook(covers);
    id<MTLTexture> two=rallyTile(cover.grain,loader);
    if(!two)return grains;
    std::map<Stuff,int> numbers;
    for(auto &b:batches){
        if(b.instance>=0 || b.blend || b.alphaTest || b.s1Reflection || b.texture<0 || (NSUInteger)b.texture>=pictures.count)continue;
        id item=pictures[(NSUInteger)b.texture];
        const Stuff stuff=[item isKindOfClass:NSDictionary.class]?rallyStuff(track,item[@"picture_sha256"],b.groundDetail):Stuff::Plain;
        if(stuff==Stuff::Plain)continue;
        auto number=numbers.find(stuff);
        if(number==numbers.end()){
            const auto look=stuffLook(stuff);
            id<MTLTexture> one=rallyTile(look.grain,loader);
            if(!one)continue;
            const bool bare=stuff==Stuff::Grass || stuff==Stuff::Heath || stuff==Stuff::Sand || stuff==Stuff::Sandstone;
            const float3 sun=simd_normalize(track==6?(float3){.2f,.95f,.2f}:(float3){.46f,.72f,.52f});
            RallyGrain grain;grain.stuff=stuff;grain.one=one;grain.two=two;
            grain.look={grainValues(look),grainValues(cover),(float4){sun.x,sun.y,sun.z,track==6?.2f:.55f},
                        (float4){track==1?2.f:bare?0.f:1.f,look.uneven,cover.uneven,0},(float4){},(float4){}};
            number=numbers.emplace(stuff,(int)grains.size()).first;
            grains.push_back(grain);
        }
        b.grain=number->second;
    }
    return grains;
}

// Where walls stand on the ground. Reads the triangles at once and draws the
// map of the course beside the rest of the loading.
static std::future<RallyGround::Map> rallyGroundMap(const std::vector<RallyGrain> &grains,const std::vector<Batch> &batches,
                                                    const Vertex *vertices,const uint32_t *indices) {
    std::vector<RallyGround::Triangle> grounds,walls;
    if(!grains.empty())for(const auto &b:batches){
        if(b.instance>=0 || b.blend || b.alphaTest || b.s1Reflection || b.texture<0 || !b.placements.empty())continue;
        const Stuff stuff=b.grain<0?Stuff::Plain:grains.at((size_t)b.grain).stuff;
        const bool ground=b.groundDetail && stuff!=Stuff::Plain && stuff!=Stuff::Masonry && stuff!=Stuff::Wood && stuff!=Stuff::Plaster;
        for(size_t n=b.first;n+2<size_t(b.first)+b.count;n+=3){
            auto corner=[&](size_t k){const auto &v=vertices[indices[n+k]];return RallyGround::Corner{v.x,v.y,v.z};};
            const RallyGround::Triangle triangle={corner(0),corner(1),corner(2)};
            walls.push_back(triangle);
            if(ground)grounds.push_back(triangle);
        }
    }
    return std::async(std::launch::async,[grounds=std::move(grounds),walls=std::move(walls)]{return RallyGround::build(grounds,walls);});
}

static void rallyShade(std::vector<RallyGrain> &grains,const RallyGround::Map &map,id<MTLDevice> device) {
    if(map.empty())return;
    auto descriptor=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG16Unorm width:(NSUInteger)map.width height:(NSUInteger)map.height mipmapped:NO];
    descriptor.storageMode=uploadStorage(device);
    id<MTLTexture> above=[device newTextureWithDescriptor:descriptor];
    if(!above)return;
    [above replaceRegion:MTLRegionMake2D(0,0,(NSUInteger)map.width,(NSUInteger)map.height) mipmapLevel:0 withBytes:map.pixels.data() bytesPerRow:(NSUInteger)map.width*4];
    for(auto &grain:grains){
        grain.above=above;
        grain.look.map=(float4){map.left,map.top,1/(map.texel*map.width),1/(map.texel*map.height)};
        grain.look.heights=(float4){map.lowest,map.range,1,110};
    }
}
