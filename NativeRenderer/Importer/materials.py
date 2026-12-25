# SPDX-License-Identifier: GPL-3.0-only
"""What the pictures of the courses show, by the first eight digits of their digests.

The app lays a grain of the same material over every solid surface
(RallySurfaces.inc), so it has to know what the largest of them are made of, and
which water and lettering has to stay as it is. In China every picture has a role
of its own for the finer pictures that the app makes (RallyScenery.inc). All
other surfaces get the usual material of their course there.
"""

# The courses in the order of the game: Wales, Sweden, China, Canada, Italy, Arizona, the stadium.
STUFF = (
    {   # Wales
        'masonry': '081c920c 0a193d5e 0cbd8e45 195fb047 4f493fb7 68497998 83b868fe 8c4f3e8b 8c5c10b7 8e8119ef a9eb6d31 ae5395f0 b05c3a8d '
            'bae40fa4 d0e433a5 d486b421 ec9dcc4f f1ed8858 fa39df76',
        'wood': '002a374b 022776fd 07c9f0b5 638997cc 6578a6d8 65d9e0ea',
        'gravel': '6c316638 6dd7dd6b cb49c0be ede5e275 f5616b96',
        'heath': '10a35182 4ce09680 5453600a df7aac1d fd187116',
        'plain': '1582e2c4 4902a696 c970a825',
        'plaster': '4d301fca c409fc56 e3cf561a',
        'rock': '4759e1cf ac9995e6 ef6b0235',
        'asphalt': 'b3ab2928 dbd1c511',
        'paving': '005030a3 14b1ca36',
    },
    {   # Sweden
        'masonry': '0296dcf2 194b6d91 1c245c48 36be3fe5 5e9b155e 6a7ca2e4 95f2718b b969a13a ba8f251f ce57dc41 d7ecd36f e30e55ba fb67ca27',
        'wood': '02cd701f 3c0f03a4 4ff11c14 6de21c93 a984325e ac45aae8 acc72053 aec47d19 e2affabd',
        'rock': '15182ae8 2a13ccaf 328fa697 40be0d93 4fe3bc34 729af13b 92296e93',
        'plaster': '654dca9e 96126ae0 b67fc9b5 b76a3a9c c72b7182',
        'ice': '201e5ec6 27ad4e19 29a0d278 9018d5be',
        'snow': '7bb99dfd 8a4b9a50 99a224a0 cd208acc',
        'plain': '393133d1 534dcc21 778e1efc 7d8661f2 acf338d2',
        'paving': 'de2961aa',
    },
    {   # China
        'gravel': '2b1354df 2f086828 65c6537a 72e7fb75 bad956c1 eccb6f03',
        'paving': '08238286 6901905d 775be5bd 8edf95c1 92e87b9b e4fa1fc5',
        'plaster': '47d176d2 72708802 8755a258',
        'dirt': '62a2782b d5f7b548',
        'masonry': '7fa12af1 e99c0965',
        'plain': 'fb6279c4 fe2765b2',
        'wood': '4a9e4435',
    },
    {   # Canada
        'wood': '01648559 08da18af 0b4ab342 1a79f697 1c3b1558 2a5c41ca 2bcb1810 36ac56dd 3a8e339c 3b2a99af 3baf4958 47956735 52b640b1 '
            '596d37cf 798c4797 7be0d058 8846e833 959d2597 97b88a42 9c3764cf a0f5c163 ca30bba9 da5b20b7 e139615f e37c6696 fefda912',
        'masonry': '0215725d 0414cb7e 04cbdf5f 0cd4d919 1f2e711a 2095137a 3fc4a6fe 51ea982c 813b238f 91d53498 b17767c8 b217a079 c1c0593b '
            'c81c8672 cab76fc6 f085455a f452d80b',
        'plaster': '1ab1fe89 35ada840 39433646 42168e26 4baccbfe 6b1fdae8 6d2cf276 7527200d 798dadfe 7e7f0675 c2f1d967 cb9c00da',
        'asphalt': '08c8470a 180e76ce 186c0f7c 3b8ee8f8 9cee1a0c',
        'dirt': '01241362 6c4f0c32',
        'plain': '0a95c9a2 277ac4ad b7a18ff9',
        'rock': '5dacf7bc 979f5ca3',
        'grass': '6170652b',
    },
    {   # Italy
        'plaster': '150b0e7b 2c2a8685 37482a50 3e1fa158 3ef177d4 47667cf2 705d3cd8 891c0383 8d0b4df9 92042927 98b03dbc a283ef78 c2d8680a '
            'c99eeec4 ce25cae1 d0a8d189 e640b593 e6b5e6be f97ba23a',
        'masonry': '18f3320d 3d2cbab7 3e31769a 56183f0b 61b44e3a 6dc1b924 781fd04b 8ddde476 9f1fb46b a1e36a98 c2e2c53a cfc20b32 d58fd975 '
            'f338c11c fa2c5c9c',
        'plain': '00de5c84 074fdc3b 0e8692fc 0f5ca897 1dca33d7 461c69cf 5bb5628d 7cf1fc3c',
        'dirt': '3fb4a48c 5ff04163 bfc68bf3 f1954544',
        'paving': '4ba53719 fd2381b8',
        'wood': 'a019b022',
    },
    {   # Arizona
        'sandstone': '028998e5 1c4d48fd 226b138f 22f170e5 2a4b7bca 30ecfb6a 40cb07f5 4353c1c1 44e674c2 5376bb22 55a2e09a 6a7cb216 7053bc55 '
            '7662ddb0 79479c6c 817ce278 861476fc 953a7c6f 95c870a7 a501ddfb d61b4626 e4733a50 eb3864f8 ebe8b14c',
        'plain': '17b5d31a 240333f1 357723ad a5ab71ba c77cc143 e58ab173 f58539c4 fe2765b2',
        'sand': '21368c6d 2df9207e 3038af77 78b9bac9 84acf6b2 f6bea50e',
        'wood': '75796110 9dcbad2f a520ed0d a889db84',
        'rock': '9c0b965a b2b035fa',
        'dirt': 'bbbf0d8c',
    },
    {   # the stadium
        'plain': '05fae499 074fdc3b 0cbf86a7 123d36c4 241ecf48 283ec30c 461c69cf 4ea67f3d 585a34a6 6288978c 67d2b4e5 7cf1fc3c 841e5ea7 '
            '8d71c34a c534e30f e8b0324f',
        'asphalt': '04d7a601 f347c15e',
        'dirt': '9968f7fa eec5a433',
        'wood': '43fb53c2 e1f75b87',
    },
)

CHINA = 2
ROLES = {
    'timber': '00e21f00 03d62c20 127cb3a9 16ea1dfd 17b7cd58 1f5e6e7d 28fb2d33 2a3d8886 3a9a089a 3ae6d1f6 3c9f8dc3 47d176d2 4a9e4435 4f8a79a0 '
        '509d3857 51a0a7f7 5b8b7e0b 6678d68e 669fe857 68cbab46 6ab54e8c 6ad0fb41 6c8b789e 6d71d7ed 72708802 7a4cf547 7d14a9e8 7d5ea1fd '
        '7f42669f 832d0cdf 8755a258 8fe91559 98f4c424 a2b9e8b3 a9d9c508 ada6d16b b2bb7c2a b5e03f3f ba919f05 bbe47487 c38a04e7 c64ffb9c '
        'decb386f eb59ce9b f206140c f3254253 f53a6c6b f7082e6c f840bdb7',
    'road': '08238286 28760e6b 2b1354df 2f086828 587cfe10 5dba47ff 5e1d3a80 62a2782b 6497f5a9 65c6537a 71dd5673 72e7fb75 76131966 9808e22d '
        'abb576de b9b951c7 bad956c1 d5f7b548 e6a4c9f7 e841ef46 eccb6f03 ee74b884',
    'forest': '15fa1897 218b7eae 32d56b80 3a9509a9 4564644b 634599a1 64189ba8 655a4a34 7e1bdd22 8351d4b3 99acd052 b11c514a bcf3d7e8 cf42b103 '
        'db12efe3 f28d6e8d fb6279c4 fe2765b2 ffa70404',
    'limestone': '106c971b 255d88b2 3f9b714a 45bfa677 4cd4f5ce 6901905d 69607d9a 775be5bd 794697e9 84d5f96d 8edf95c1 92e87b9b b5d72ca8 e10a62e2 '
        'e44b24ff e4fa1fc5 ea44d083 ed50c8d8',
    'brick': '0071d8b1 14e26d29 1657b11c 1d21e02a 4bc153ee 62d97faa 647c8be5 69be15a1 7fa12af1 81cd2787 8a23ea0c 8d0c425f a688e848 a9494e8d '
        'aa51ee18 f9c68dfd',
    'cliff': '053ab28f 21d6396e 32b5dba7 442be049 66eabf90 7626e1c1 78b8777f 9dea62b2 a6eaff9b a977bc7c c2ec86b6 ca553a5b d4327248 e5f33039 '
        'eab2e045 f5386aa1',
    'roof': '18b3238f 44307c33 4bcd52d2 693a1a46 74671cc8 79d01a1a 84911a3d 9023fc7c a8686717 bf47bc2d c770bab7 d2bdfd44 e4a9cbe1 e50107b7 '
        'e56eded6 ea20cfd8',
    'window': '0a3af265 1f63d911 1fb293ba 3670bfa9 4e5f1fbc 59049d17 93e46d3b b39076fb d9e2b841',
    'lettering': '22a5b080 48f0c5d0 5bae33ac 67cbd3b0 6c16d8a8 97b6a2fd',
    'eaves': '4d52ac00 7743b137 a963e456 b2292a4c',
    'wall': '1954785c 6cd193e5 e99c0965',
    'crowd': '7dfa96fd dc5a1a3e',
    'gate': '07549d41 ff6cce22',
    'elm': 'd0406eab',
    'fan': 'd164f0b9',
    'fir': 'fba33ba9',
    'group': 'ab62a6c0',
    'photographer': 'c4f03a1d',
    'poplar': 'f600c19d',
}


def turned(groups):
    return {digest: name for name, digests in groups.items() for digest in digests.split()}


KNOWN = tuple(turned(groups) for groups in STUFF)
KNOWN_ROLES = turned(ROLES)


def describe(track, texture):
    """The same picture with what is known about it."""
    digest = texture.get('picture_sha256', '')[:8]
    found = {'stuff': KNOWN[track].get(digest), 'role': KNOWN_ROLES.get(digest) if track == CHINA else None}
    return {**texture, **{key: value for key, value in found.items() if value}}
