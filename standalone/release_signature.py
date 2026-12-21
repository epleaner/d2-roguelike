"""Verify the publisher's Ed25519 signature, independently of the download host."""
from __future__ import annotations

import json
import re

PUBLIC_KEY = bytes.fromhex('f4c9478c9b642b4b58aa26ff9437703ef199c2938904dd0b9a3a3fc436fb65ec')
MANIFEST = 'release-manifest.json'
SIGNATURE = MANIFEST + '.sig'
MAX_MANIFEST = 16384


def version_number(tag: str) -> tuple[int, ...]:
    if not isinstance(tag, str) or not re.fullmatch(r'v[0-9]{1,9}(?:\.[0-9]{1,9}){0,2}', tag):
        raise ValueError('Invalid release version')
    return tuple(map(int, tag[1:].split('.')))


def verify(proof: dict, version: str) -> dict:
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

    if (not isinstance(proof, dict) or not isinstance(proof.get('manifest'), str)
            or not 0 < len(proof['manifest']) <= MAX_MANIFEST
            or not isinstance(proof.get('signature'), str) or len(proof['signature']) != 128):
        raise ValueError('A signed release is required. Connect to the internet to update The Abyss.')
    try:
        Ed25519PublicKey.from_public_bytes(PUBLIC_KEY).verify(
            bytes.fromhex(proof['signature']), proof['manifest'].encode('utf-8'))
    except (ValueError, InvalidSignature) as error:
        raise ValueError('The Abyss release signature is invalid. Do not run this update.') from error
    manifest = json.loads(proof['manifest'])
    if (not isinstance(manifest, dict) or manifest.get('schema') != 'pd2-abyss-release-v1'
            or manifest.get('version') != version or not isinstance(manifest.get('assets'), dict)
            or not isinstance(manifest.get('revision'), str) or not isinstance(manifest.get('dll_sha256'), str)):
        raise ValueError('The signed manifest does not match this release')
    return manifest


def verify_install(proof: dict, version: str, revision: str, dll_sha256: str) -> None:
    manifest = verify(proof, version)
    if manifest['revision'] != revision or manifest['dll_sha256'] != dll_sha256:
        raise ValueError('The native module or revision does not match the signed release')
