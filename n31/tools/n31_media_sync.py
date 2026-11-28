#!/usr/bin/env python3
"""
Unified Finder/iTunes sync configuration, Bluetooth audio routing, Voice Memos
recordings directory, and Creative Commons sample media + iTunesDB generator
for all N31 iOS 1-10 rootfs builders.
"""

from __future__ import annotations

import os
import plistlib
import shutil
import sqlite3
import struct
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parents[2]
SAMPLE_MEDIA_DIR = ROOT_DIR / "resources/sample_media"

# Standard sync / activation / FairPlay / AirTraffic LaunchDaemon names to retain
SYNC_DAEMON_EXACT = {
    "com.apple.mobile.lockdown.plist",
    "com.apple.mobile.lockbot.plist",
    "com.apple.mobilecheckpoint.checkpointd.plist",
    "com.apple.medialibraryd.plist",
    "com.apple.afcd.plist",
    "com.apple.mobile.notification_proxy.plist",
    "com.apple.mobile.installation_proxy.plist",
    "com.apple.mobile.house_arrest.plist",
    "com.apple.mobile.sync_data_class.plist",
    "com.apple.springboardservices.plist",
    "com.apple.syslog_relay.plist",
    "com.apple.mobilebackup2.plist",
    "com.apple.mobile.mobile_image_mounter.plist",
}


def is_sync_daemon_plist(name: str) -> bool:
    """Return True if this LaunchDaemon plist is needed for Finder/iTunes sync."""
    if name in SYNC_DAEMON_EXACT:
        return True
    return False


# ---------------------------------------------------------------------------
# Minimal, spec-compliant Apple iTunesDB (mhbd) writer for sample CC media.
# Compatible with iOS 1-2 directly, auto-imported by MusicLibrary.framework
# on iOS 3-4 into Library.itdb/Locations.itdb, and accepted by Finder/iTunes.
# ---------------------------------------------------------------------------
def _mhod_str(mhod_type: int, text: str) -> bytes:
    encoded = text.encode("utf-16-le")
    # Standard string MHOD: 24-byte header + 16-byte string payload header + UTF-16LE bytes
    body = struct.pack("<IIII", 1, len(encoded), 1, 0) + encoded
    hdr = struct.pack("<4sIIIII", b"mhod", 24, 24 + len(body), mhod_type, 0, 0)
    return hdr + body


def _mhit(
    track_id: int,
    dbid: int,
    file_size: int,
    length_ms: int,
    bitrate: int,
    samplerate: int,
    media_type: int,
    movie_flag: int,
    filetype_4cc: bytes,
    title: str,
    location: str,
    artist: str,
    album: str,
    genre: str,
    filetype_desc: str,
    track_num: int = 1,
    total_tracks: int = 1,
    year: int = 2014,
) -> bytes:
    mhods = [
        _mhod_str(1, title),
        _mhod_str(2, location),
        _mhod_str(3, album),
        _mhod_str(4, artist),
        _mhod_str(5, genre),
        _mhod_str(6, filetype_desc),
    ]
    children = b"".join(mhods)
    # 0x184-byte MHIT header (version 0x19 / iOS 1-4 standard)
    hdr = bytearray(0x184)
    hdr[0x00:0x04] = b"mhit"
    struct.pack_into("<I", hdr, 0x04, len(hdr))
    struct.pack_into("<I", hdr, 0x08, len(hdr) + len(children))
    struct.pack_into("<I", hdr, 0x0C, len(mhods))
    struct.pack_into("<I", hdr, 0x10, track_id)
    struct.pack_into("<I", hdr, 0x14, 1)  # visible = 1
    hdr[0x18:0x1C] = filetype_4cc[:4].ljust(4, b" ")
    hdr[0x1C] = 0  # CBR/AAC
    hdr[0x1D] = 0  # MP4/AAC
    hdr[0x1E] = 0  # compilation
    hdr[0x1F] = 0  # rating
    mac_epoch = 3786825600  # 2024-01-01 in HFS+ seconds since 1904
    struct.pack_into("<I", hdr, 0x20, mac_epoch)  # last modified
    struct.pack_into("<I", hdr, 0x24, file_size)
    struct.pack_into("<I", hdr, 0x28, length_ms)
    struct.pack_into("<I", hdr, 0x2C, track_num)
    struct.pack_into("<I", hdr, 0x30, total_tracks)
    struct.pack_into("<I", hdr, 0x34, year)
    struct.pack_into("<I", hdr, 0x38, bitrate)
    struct.pack_into("<I", hdr, 0x3C, samplerate << 16)
    struct.pack_into("<I", hdr, 0x64, mac_epoch)  # date added
    struct.pack_into("<Q", hdr, 0x70, dbid)
    struct.pack_into("<H", hdr, 0x80, 1)  # checked / unk
    struct.pack_into("<H", hdr, 0x9C, 1)  # disc_num
    struct.pack_into("<H", hdr, 0x9E, 1)  # disc_total
    hdr[0xB0] = movie_flag & 0xFF
    struct.pack_into("<I", hdr, 0xD0, media_type)  # 0x1=Audio, 0x2=Movie
    struct.pack_into("<Q", hdr, 0xF4, dbid)  # dbid2
    return bytes(hdr) + children


def _mhip(track_id: int, group_id: int) -> bytes:
    hdr = bytearray(0x4C)
    hdr[0x00:0x04] = b"mhip"
    struct.pack_into("<I", hdr, 0x04, len(hdr))
    struct.pack_into("<I", hdr, 0x08, len(hdr))
    struct.pack_into("<I", hdr, 0x0C, 0)  # num mhods
    struct.pack_into("<I", hdr, 0x14, group_id)
    struct.pack_into("<I", hdr, 0x18, track_id)
    return bytes(hdr)


def _mhyp(name: str, pl_id: int, track_ids: list[int], is_master: int = 0) -> bytes:
    title_mhod = _mhod_str(1, name)
    mhips = b"".join(_mhip(tid, idx + 1) for idx, tid in enumerate(track_ids))
    hdr = bytearray(0x6C)
    hdr[0x00:0x04] = b"mhyp"
    struct.pack_into("<I", hdr, 0x04, len(hdr))
    struct.pack_into("<I", hdr, 0x08, len(hdr) + len(title_mhod) + len(mhips))
    struct.pack_into("<I", hdr, 0x0C, 1)  # 1 mhod (playlist name)
    struct.pack_into("<I", hdr, 0x10, len(track_ids))
    struct.pack_into("<I", hdr, 0x14, is_master)
    struct.pack_into("<I", hdr, 0x18, 3786825600)
    struct.pack_into("<Q", hdr, 0x1C, pl_id)
    struct.pack_into("<I", hdr, 0x2C, 1)  # sort order = manual
    return bytes(hdr) + title_mhod + mhips


def _mhsd(ds_type: int, payload: bytes) -> bytes:
    hdr = bytearray(0x60)
    hdr[0x00:0x04] = b"mhsd"
    struct.pack_into("<I", hdr, 0x04, len(hdr))
    struct.pack_into("<I", hdr, 0x08, len(hdr) + len(payload))
    struct.pack_into("<I", hdr, 0x0C, ds_type)
    return bytes(hdr) + payload


def build_sample_itunesdb(song_size: int, video_size: int, wav_mode: bool = False) -> bytes:
    t1 = _mhit(
        track_id=1,
        dbid=0x4E33310000000001,
        file_size=song_size,
        length_ms=15000 if wav_mode else 205000,
        bitrate=1411 if wav_mode else 96,
        samplerate=44100,
        media_type=0x00000001,  # Audio
        movie_flag=0,
        filetype_4cc=b"WAV " if wav_mode else b"M4A ",
        title="Carefree",
        location=":iTunes_Control:Music:F00:CARE.wav" if wav_mode else ":iTunes_Control:Music:F00:CARE.m4a",
        artist="Kevin MacLeod",
        album="Incompetech (CC BY 4.0)",
        genre="Acoustic",
        filetype_desc="WAV audio file" if wav_mode else "AAC audio file",
        track_num=1,
        total_tracks=1,
        year=2014,
    )
    t2 = _mhit(
        track_id=2,
        dbid=0x4E33310000000002,
        file_size=video_size,
        length_ms=15000,
        bitrate=380,
        samplerate=44100,
        media_type=0x00000002,  # Movie / Video
        movie_flag=1,
        filetype_4cc=b"M4V ",
        title="Big Buck Bunny",
        location=":iTunes_Control:Music:F00:BUNN.m4v",
        artist="Blender Foundation",
        album="Open Movie (CC BY 3.0)",
        genre="Animation",
        filetype_desc="MPEG-4 video file",
        track_num=1,
        total_tracks=1,
        year=2008,
    )

    mhlt = bytearray(0x5C)
    mhlt[0x00:0x04] = b"mhlt"
    struct.pack_into("<I", mhlt, 0x04, len(mhlt))
    struct.pack_into("<I", mhlt, 0x08, 2)  # 2 tracks
    ds1 = _mhsd(1, bytes(mhlt) + t1 + t2)

    pl_master = _mhyp("iPod nano", 0x4E33311000000001, [1, 2], is_master=1)
    pl_music = _mhyp("Music", 0x4E33311000000002, [1], is_master=0)
    pl_videos = _mhyp("Videos", 0x4E33311000000003, [2], is_master=0)

    mhlp = bytearray(0x5C)
    mhlp[0x00:0x04] = b"mhlp"
    struct.pack_into("<I", mhlp, 0x04, len(mhlp))
    struct.pack_into("<I", mhlp, 0x08, 3)  # 3 playlists
    ds2 = _mhsd(2, bytes(mhlp) + pl_master + pl_music + pl_videos)

    # Dataset 3 (podcast list) mirrors master playlist for iTunes compatibility
    mhlp3 = bytearray(0x5C)
    mhlp3[0x00:0x04] = b"mhlp"
    struct.pack_into("<I", mhlp3, 0x04, len(mhlp3))
    struct.pack_into("<I", mhlp3, 0x08, 1)
    ds3 = _mhsd(3, bytes(mhlp3) + pl_master)

    children = ds1 + ds2 + ds3
    mhbd = bytearray(0xBC)
    mhbd[0x00:0x04] = b"mhbd"
    struct.pack_into("<I", mhbd, 0x04, len(mhbd))
    struct.pack_into("<I", mhbd, 0x08, len(mhbd) + len(children))
    struct.pack_into("<I", mhbd, 0x0C, 1)
    struct.pack_into("<I", mhbd, 0x10, 0x19)  # iTunes 7.x/iOS compatible DB version
    struct.pack_into("<I", mhbd, 0x14, 3)  # 3 datasets
    struct.pack_into("<Q", mhbd, 0x18, 0x4E3331DB00000001)  # db id
    struct.pack_into("<H", mhbd, 0x20, 2)  # platform = iPod/iOS
    mhbd[0x46:0x48] = b"en"
    struct.pack_into("<Q", mhbd, 0x48, 0x4E3331DB00000001)
    return bytes(mhbd) + children


def _make_itunes_prefs() -> bytes:
    """Minimal valid iTunesPrefs (frpd) record with Manually Manage Music enabled
    so Finder/AMPDevicesAgent never auto-wipes the pre-seeded library on USB plug-in."""
    buf = bytearray(0xA4)
    buf[0x00:0x04] = b"frpd"
    struct.pack_into("<I", buf, 0x04, 0x00010001)
    struct.pack_into("<I", buf, 0x08, 0x00000001)
    buf[0x0A] = 0x00  # do NOT auto-open / auto-sync on connect
    buf[0x0C] = 0x01  # manually manage music & videos (prevents empty-library auto-wipe!)
    return bytes(buf)


def build_ios34_itlp(
    itlp_dir: Path,
    song_size: int,
    video_size: int,
    ios_major: int = 3,
    itunes_cmds_exec: str | None = None,
) -> None:
    """
    Create native Apple iOS 3/4 SQLite Media Library (iTunes Library.itlp)
    containing Carefree.m4a (song) and BigBuckBunny.m4v (movie).
    Schema matches iOS 3.1.3 (uv=8) and iOS 4.x (uv=11 with iOS 4 columns).
    """
    if itlp_dir.exists():
        shutil.rmtree(itlp_dir, ignore_errors=True)
    itlp_dir.mkdir(parents=True, exist_ok=True)
    os.chmod(itlp_dir, 0o777)

    # 1. Library.itdb
    lib_path = itlp_dir / "Library.itdb"
    con = sqlite3.connect(str(lib_path))
    if ios_major >= 4:
        con.executescript(
            """
            CREATE TABLE _SqliteDatabaseProperties (key TEXT, value TEXT, UNIQUE(key));
            CREATE TABLE album (pid INTEGER NOT NULL, kind INTEGER, artwork_status INTEGER, artwork_item_pid INTEGER, artist_pid INTEGER, user_rating INTEGER, name TEXT, name_order INTEGER, all_compilations INTEGER, feed_url TEXT, season_number INTEGER, sort_name TEXT, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, name_blank INTEGER NOT NULL DEFAULT 0, name_order_section INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, artist TEXT NOT NULL DEFAULT '', sort_artist TEXT NOT NULL DEFAULT '', sort_artist_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE album_artist (pid INTEGER NOT NULL, kind INTEGER, artwork_status INTEGER, artwork_album_pid INTEGER, name TEXT, name_order INTEGER, sort_name TEXT, name_blank INTEGER NOT NULL DEFAULT 0, name_order_section INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE avformat_info (item_pid INTEGER NOT NULL, sub_id INTEGER NOT NULL DEFAULT 0, audio_format INTEGER, duration INTEGER, gapless_heuristic_info INTEGER, gapless_encoding_delay INTEGER, gapless_encoding_drain INTEGER, gapless_last_frame_resynch INTEGER, volume_normalization_energy INTEGER, PRIMARY KEY (item_pid, sub_id));
            CREATE TABLE composer (pid INTEGER NOT NULL, name TEXT, name_order INTEGER, sort_name TEXT, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, name_blank INTEGER NOT NULL DEFAULT 0, name_order_section INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE container (pid INTEGER PRIMARY KEY, distinguished_kind INTEGER, name TEXT, name_order INTEGER, description TEXT, parent_pid INTEGER, media_kinds INTEGER, is_hidden INTEGER, workout_template_id INTEGER, smart_is_folder INTEGER, smart_is_dynamic INTEGER, smart_is_filtered INTEGER, smart_is_genius INTEGER, smart_enabled_only INTEGER, smart_is_limited INTEGER, smart_limit_kind INTEGER, smart_limit_order INTEGER, smart_limit_value INTEGER, smart_reverse_limit_order INTEGER, smart_criteria BLOB, date_created INTEGER DEFAULT 0, date_modified INTEGER DEFAULT 0);
            CREATE TABLE container_seed (ROWID INTEGER PRIMARY KEY, container_pid INTEGER NOT NULL, item_pid INTEGER NOT NULL, seed_order INTEGER DEFAULT 0, UNIQUE (container_pid, item_pid));
            CREATE TABLE db_info (pid INTEGER PRIMARY KEY, primary_container_pid INTEGER, media_folder_url TEXT, audio_language INTEGER, subtitle_language INTEGER, bib BLOB, rib BLOB);
            CREATE TABLE ext_item_view_membership (item_pid INTEGER PRIMARY KEY, movie_mbr INTEGER, movie_rental_mbr INTEGER);
            CREATE TABLE genre_map (id INTEGER NOT NULL, genre TEXT NOT NULL, genre_order INTEGER DEFAULT 0, genre_blank INTEGER NOT NULL DEFAULT 0, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, genre_order_section INTEGER NOT NULL DEFAULT 0, genre_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (id), UNIQUE (genre));
            CREATE TABLE item (pid INTEGER NOT NULL, revision_level INTEGER, media_kind INTEGER DEFAULT 0, is_itunes_u INTEGER DEFAULT 0, is_song INTEGER DEFAULT 0, is_audio_book INTEGER DEFAULT 0, is_music_video INTEGER DEFAULT 0, is_movie INTEGER DEFAULT 0, is_tv_show INTEGER DEFAULT 0, is_ringtone INTEGER DEFAULT 0, is_voice_memo INTEGER DEFAULT 0, is_book INTEGER DEFAULT 0, is_digital_booklet INTEGER DEFAULT 0, is_rental INTEGER DEFAULT 0, is_podcast INTEGER DEFAULT 0, date_modified INTEGER DEFAULT 0, date_backed_up INTEGER DEFAULT 0, year INTEGER DEFAULT 0, content_rating INTEGER DEFAULT 0, content_rating_level INTEGER DEFAULT 0, is_compilation INTEGER, is_user_disabled INTEGER DEFAULT 0, remember_bookmark INTEGER DEFAULT 0, exclude_from_shuffle INTEGER DEFAULT 0, part_of_gapless_album INTEGER DEFAULT 0, chosen_by_auto_fill INTEGER DEFAULT 0, artwork_status INTEGER, artwork_cache_id INTEGER DEFAULT 0, start_time_ms REAL DEFAULT 0, stop_time_ms REAL DEFAULT 0, total_time_ms REAL DEFAULT 0, total_burn_time_ms REAL, track_number INTEGER DEFAULT 0, track_count INTEGER DEFAULT 0, disc_number INTEGER DEFAULT 0, disc_count INTEGER DEFAULT 0, bpm INTEGER DEFAULT 0, relative_volume INTEGER, eq_preset TEXT, radio_stream_status TEXT, genius_id INTEGER DEFAULT 0, genre_id INTEGER DEFAULT 0, category_id INTEGER DEFAULT 0, album_pid INTEGER DEFAULT 0, artist_pid INTEGER DEFAULT 0, album_artist_pid INTEGER NOT NULL DEFAULT 0, composer_pid INTEGER DEFAULT 0, title TEXT, artist TEXT, album TEXT, album_artist TEXT, composer TEXT, sort_title TEXT, sort_artist TEXT, sort_album TEXT, sort_album_artist TEXT, sort_composer TEXT, title_order INTEGER, artist_order INTEGER, album_order INTEGER, genre_order INTEGER, composer_order INTEGER, album_artist_order INTEGER, album_by_artist_order INTEGER, series_name_order INTEGER, comment TEXT, grouping TEXT, description TEXT, description_long TEXT, copyright TEXT, in_songs_collection INTEGER NOT NULL DEFAULT 0, title_blank INTEGER NOT NULL DEFAULT 0, artist_blank INTEGER NOT NULL DEFAULT 0, album_artist_blank INTEGER NOT NULL DEFAULT 0, album_blank INTEGER NOT NULL DEFAULT 0, composer_blank INTEGER NOT NULL DEFAULT 0, grouping_blank INTEGER NOT NULL DEFAULT 0, is_audible_audio_book NOT NULL DEFAULT 0, title_order_section INTEGER DEFAULT 0, artist_order_section INTEGER DEFAULT 0, album_order_section INTEGER DEFAULT 0, album_artist_order_section INTEGER DEFAULT 0, composer_order_section INTEGER DEFAULT 0, genre_order_section INTEGER DEFAULT 0, series_name_order_section INTEGER DEFAULT 0, sort_title_section INTEGER NOT NULL DEFAULT 0, sort_artist_section INTEGER NOT NULL DEFAULT 0, sort_album_section INTEGER NOT NULL DEFAULT 0, sort_album_artist_section INTEGER NOT NULL DEFAULT 0, sort_composer_section INTEGER NOT NULL DEFAULT 0, genre_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE item_artist (pid INTEGER NOT NULL, kind INTEGER, artwork_status INTEGER, artwork_album_pid INTEGER, name TEXT, name_order INTEGER, sort_name TEXT, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, name_blank INTEGER NOT NULL DEFAULT 0, name_order_section INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE item_to_container (item_pid INTEGER, container_pid INTEGER, physical_order INTEGER, shuffle_order INTEGER DEFAULT 0);
            CREATE TABLE item_to_container_orig (item_pid INTEGER, container_pid INTEGER, physical_order INTEGER);
            CREATE TABLE ml_database_status (key TEXT, value TEXT, PRIMARY KEY(key));
            CREATE TABLE podcast_info (item_pid INTEGER PRIMARY KEY, external_guid TEXT, feed_url TEXT, feed_keywords TEXT);
            CREATE TABLE store_info (item_pid INTEGER NOT NULL, store_kind INTEGER, date_purchased INTEGER DEFAULT 0, date_released INTEGER DEFAULT 0, account_id INTEGER, key_versions INTEGER, key_platform_id INTEGER, key_id INTEGER, store_item_id INTEGER, store_link_id INTEGER, composer_id INTEGER, artist_id INTEGER, playlist_id INTEGER, storefront_id INTEGER, relevance REAL, popularity REAL, PRIMARY KEY (item_pid));
            CREATE TABLE store_link (id INTEGER PRIMARY KEY, url TEXT);
            CREATE TABLE category_map (id INTEGER NOT NULL, category TEXT NOT NULL, PRIMARY KEY (id), UNIQUE (category));
            CREATE TABLE video_info (item_pid INTEGER PRIMARY KEY, has_alternate_audio INTEGER, has_subtitles INTEGER, has_closed_captions INTEGER, season_number INTEGER, audio_track_id INTEGER, subtitle_track_id INTEGER, series_name TEXT, sort_series_name TEXT, episode_id TEXT, episode_sort_id INTEGER, network_name TEXT, extended_content_rating TEXT, movie_info TEXT);
            """
        )
    else:
        con.executescript(
            """
            CREATE TABLE _SqliteDatabaseProperties (key TEXT, value TEXT, UNIQUE(key));
            CREATE TABLE album (pid INTEGER NOT NULL, kind INTEGER, artwork_status INTEGER, artwork_item_pid INTEGER, artist_pid INTEGER, user_rating INTEGER, name TEXT, name_order INTEGER, all_compilations INTEGER, feed_url TEXT, season_number INTEGER, sort_name TEXT, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, name_blank INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, artist TEXT NOT NULL DEFAULT '', sort_artist TEXT NOT NULL DEFAULT '', sort_artist_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE album_artist (pid INTEGER NOT NULL, kind INTEGER, artwork_status INTEGER, artwork_album_pid INTEGER, name TEXT, name_order INTEGER, sort_name TEXT, name_blank INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE avformat_info (item_pid INTEGER NOT NULL, sub_id INTEGER NOT NULL DEFAULT 0, audio_format INTEGER, duration INTEGER, gapless_heuristic_info INTEGER, gapless_encoding_delay INTEGER, gapless_encoding_drain INTEGER, gapless_last_frame_resynch INTEGER, volume_normalization_energy INTEGER, PRIMARY KEY (item_pid, sub_id));
            CREATE TABLE composer (pid INTEGER NOT NULL, name TEXT, name_order INTEGER, sort_name TEXT, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, name_blank INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE container (pid INTEGER PRIMARY KEY, distinguished_kind INTEGER, name TEXT, name_order INTEGER, description TEXT, parent_pid INTEGER, media_kinds INTEGER, is_hidden INTEGER, workout_template_id INTEGER, smart_is_folder INTEGER, smart_is_dynamic INTEGER, smart_is_filtered INTEGER, smart_is_genius INTEGER, smart_enabled_only INTEGER, smart_is_limited INTEGER, smart_limit_kind INTEGER, smart_limit_order INTEGER, smart_limit_value INTEGER, smart_reverse_limit_order INTEGER, smart_criteria BLOB);
            CREATE TABLE container_seed (ROWID INTEGER PRIMARY KEY, container_pid INTEGER NOT NULL, item_pid INTEGER NOT NULL, seed_order INTEGER DEFAULT 0, UNIQUE (container_pid, item_pid));
            CREATE TABLE db_info (pid INTEGER PRIMARY KEY, primary_container_pid INTEGER, media_folder_url TEXT, audio_language INTEGER, subtitle_language INTEGER, bib BLOB, rib BLOB);
            CREATE TABLE ext_item_view_membership (item_pid INTEGER PRIMARY KEY, movie_mbr INTEGER, movie_rental_mbr INTEGER);
            CREATE TABLE genre_map (id INTEGER NOT NULL, genre TEXT NOT NULL, genre_order INTEGER DEFAULT 0, genre_blank INTEGER NOT NULL DEFAULT 0, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, genre_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (id), UNIQUE (genre));
            CREATE TABLE item (pid INTEGER NOT NULL, revision_level INTEGER, media_kind INTEGER DEFAULT 0, is_itunes_u INTEGER DEFAULT 0, is_song INTEGER DEFAULT 0, is_audio_book INTEGER DEFAULT 0, is_music_video INTEGER DEFAULT 0, is_movie INTEGER DEFAULT 0, is_tv_show INTEGER DEFAULT 0, is_ringtone INTEGER DEFAULT 0, is_voice_memo INTEGER DEFAULT 0, is_rental INTEGER DEFAULT 0, is_podcast INTEGER DEFAULT 0, date_modified INTEGER DEFAULT 0, date_backed_up INTEGER DEFAULT 0, year INTEGER DEFAULT 0, content_rating INTEGER DEFAULT 0, content_rating_level INTEGER DEFAULT 0, is_compilation INTEGER, is_user_disabled INTEGER DEFAULT 0, remember_bookmark INTEGER DEFAULT 0, exclude_from_shuffle INTEGER DEFAULT 0, artwork_status INTEGER, artwork_cache_id INTEGER DEFAULT 0, start_time_ms REAL DEFAULT 0, stop_time_ms REAL DEFAULT 0, total_time_ms REAL DEFAULT 0, total_burn_time_ms REAL, track_number INTEGER DEFAULT 0, track_count INTEGER DEFAULT 0, disc_number INTEGER DEFAULT 0, disc_count INTEGER DEFAULT 0, bpm INTEGER DEFAULT 0, relative_volume INTEGER, eq_preset TEXT, radio_stream_status TEXT, genius_id INTEGER DEFAULT 0, genre_id INTEGER DEFAULT 0, category_id INTEGER DEFAULT 0, album_pid INTEGER DEFAULT 0, artist_pid INTEGER DEFAULT 0, composer_pid INTEGER DEFAULT 0, title TEXT, artist TEXT, album TEXT, album_artist TEXT, composer TEXT, sort_title TEXT, sort_artist TEXT, sort_album TEXT, sort_album_artist TEXT, sort_composer TEXT, title_order INTEGER, artist_order INTEGER, album_order INTEGER, genre_order INTEGER, composer_order INTEGER, album_artist_order INTEGER, album_by_artist_order INTEGER, series_name_order INTEGER, comment TEXT, grouping TEXT, description TEXT, description_long TEXT, in_songs_collection INTEGER NOT NULL DEFAULT 0, title_blank INTEGER NOT NULL DEFAULT 0, artist_blank INTEGER NOT NULL DEFAULT 0, album_artist_blank INTEGER NOT NULL DEFAULT 0, album_blank INTEGER NOT NULL DEFAULT 0, composer_blank INTEGER NOT NULL DEFAULT 0, grouping_blank INTEGER NOT NULL DEFAULT 0, title_section_order BLOB, artist_section_order BLOB, album_section_order BLOB, album_artist_section_order BLOB, composer_section_order BLOB, genre_section_order BLOB, series_name_section_order BLOB, is_audible_audio_book NOT NULL DEFAULT 0, sort_title_section INTEGER NOT NULL DEFAULT 0, sort_artist_section INTEGER NOT NULL DEFAULT 0, sort_album_section INTEGER NOT NULL DEFAULT 0, sort_album_artist_section INTEGER NOT NULL DEFAULT 0, sort_composer_section INTEGER NOT NULL DEFAULT 0, genre_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE item_artist (pid INTEGER NOT NULL, kind INTEGER, artwork_status INTEGER, artwork_album_pid INTEGER, name TEXT, name_order INTEGER, sort_name TEXT, has_song INTEGER NOT NULL DEFAULT 0, has_audio_book INTEGER NOT NULL DEFAULT 0, has_music_video INTEGER NOT NULL DEFAULT 0, has_movie INTEGER NOT NULL DEFAULT 0, has_tv_show INTEGER NOT NULL DEFAULT 0, has_ringtone INTEGER NOT NULL DEFAULT 0, has_voice_memo INTEGER NOT NULL DEFAULT 0, has_rental INTEGER NOT NULL DEFAULT 0, has_podcast INTEGER NOT NULL DEFAULT 0, has_audible_audio_book INTEGER NOT NULL DEFAULT 0, has_compilation INTEGER NOT NULL DEFAULT 0, name_blank INTEGER NOT NULL DEFAULT 0, sort_name_section INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (pid));
            CREATE TABLE item_to_container (item_pid INTEGER, container_pid INTEGER, physical_order INTEGER);
            CREATE TABLE ml_database_status (key TEXT, value TEXT, PRIMARY KEY(key));
            CREATE TABLE podcast_info (item_pid INTEGER PRIMARY KEY, external_guid TEXT, feed_url TEXT, feed_keywords TEXT);
            CREATE TABLE store_info (item_pid INTEGER NOT NULL, store_kind INTEGER, date_purchased INTEGER DEFAULT 0, date_released INTEGER DEFAULT 0, account_id INTEGER, key_versions INTEGER, key_platform_id INTEGER, key_id INTEGER, store_item_id INTEGER, store_link_id INTEGER, composer_id INTEGER, artist_id INTEGER, playlist_id INTEGER, storefront_id INTEGER, relevance REAL, popularity REAL, PRIMARY KEY (item_pid));
            CREATE TABLE store_link (id INTEGER PRIMARY KEY, url TEXT);
            CREATE TABLE category_map (id INTEGER NOT NULL, category TEXT NOT NULL, PRIMARY KEY (id), UNIQUE (category));
            CREATE TABLE video_info (item_pid INTEGER PRIMARY KEY, has_alternate_audio INTEGER, has_subtitles INTEGER, has_closed_captions INTEGER, season_number INTEGER, audio_track_id INTEGER, subtitle_track_id INTEGER, series_name TEXT, sort_series_name TEXT, episode_id TEXT, episode_sort_id INTEGER, network_name TEXT, extended_content_rating TEXT, movie_info TEXT);
            """
        )
    con.executemany(
        "INSERT INTO _SqliteDatabaseProperties (key, value) VALUES (?, ?)",
        [
            ("_ClientVersion", "20"),
            ("_UniqueIdentifier", "4E333100-CC00-4000-A000-000000000001"),
            ("OrderingLanguage", "en"),
            ("iTunesDB_SyncGenerationID", "1001"),
            ("iTunesDB_MTModDate", "3786825600"),
            ("iTunesDB_FileSize", "0"),
        ],
    )
    cmds_ver = itunes_cmds_exec or ("141" if ios_major >= 4 else "19")
    con.executemany(
        "INSERT INTO ml_database_status (key, value) VALUES (?, ?)",
        [("iTunesCommandsExecuted", str(cmds_ver)), ("triggersVersion", "4")],
    )
    con.execute(
        "INSERT INTO db_info (pid, primary_container_pid, media_folder_url, audio_language, subtitle_language) VALUES (1, 100, '', 0, 0)"
    )
    con.executemany(
        "INSERT INTO genre_map (id, genre, genre_order, has_song, has_movie, genre_section) VALUES (?, ?, ?, ?, ?, ?)",
        [
            (1, "Acoustic", 100, 1, 0, 1),
            (2, "Animation", 200, 0, 1, 1),
        ],
    )
    con.executemany(
        "INSERT INTO item_artist (pid, kind, name, name_order, sort_name, has_song, has_movie, sort_name_section) VALUES (?, 2, ?, ?, ?, ?, ?, ?)",
        [
            (10, "Kevin MacLeod", 100, "Kevin MacLeod", 1, 0, 11),
            (20, "Blender Foundation", 200, "Blender Foundation", 0, 1, 2),
        ],
    )
    con.executemany(
        "INSERT INTO album_artist (pid, kind, name, name_order, sort_name, sort_name_section) VALUES (?, 7, ?, ?, ?, ?)",
        [
            (10, "Kevin MacLeod", 100, "Kevin MacLeod", 11),
            (20, "Blender Foundation", 200, "Blender Foundation", 2),
        ],
    )
    con.executemany(
        "INSERT INTO album (pid, kind, artist_pid, name, name_order, sort_name, has_song, has_movie, sort_name_section, artist, sort_artist, sort_artist_section) VALUES (?, 2, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        [
            (11, 10, "Incompetech (CC BY 4.0)", 100, "Incompetech (CC BY 4.0)", 1, 0, 9, "Kevin MacLeod", "Kevin MacLeod", 11),
            (21, 20, "Open Movie (CC BY 3.0)", 200, "Open Movie (CC BY 3.0)", 0, 1, 15, "Blender Foundation", "Blender Foundation", 2),
        ],
    )
    # Item 1001: Carefree.m4a (song, media_kind=1 -> (media_kind & 1) != 0)
    con.execute(
        """
        INSERT INTO item (
            pid, revision_level, media_kind, is_song, is_movie, date_modified, year,
            total_time_ms, track_number, track_count, disc_number, disc_count,
            genre_id, album_pid, artist_pid, composer_pid,
            title, artist, album, album_artist, composer,
            sort_title, sort_artist, sort_album, sort_album_artist, sort_composer,
            title_order, artist_order, album_order, genre_order, composer_order,
            album_artist_order, album_by_artist_order, series_name_order,
            in_songs_collection, sort_title_section, sort_artist_section, sort_album_section,
            sort_album_artist_section, genre_section
        ) VALUES (
            1001, 1, 1, 1, 0, 3786825600, 2014,
            205000.0, 1, 1, 1, 1,
            1, 11, 10, 0,
            'Carefree', 'Kevin MacLeod', 'Incompetech (CC BY 4.0)', 'Kevin MacLeod', '',
            'Carefree', 'Kevin MacLeod', 'Incompetech (CC BY 4.0)', 'Kevin MacLeod', '',
            100, 100, 100, 100, 0,
            100, 100, 0,
            1, 3, 11, 9,
            11, 1
        )
        """
    )
    # Item 1002: BigBuckBunny.m4v (movie, media_kind=2 -> (media_kind & 2) != 0)
    con.execute(
        """
        INSERT INTO item (
            pid, revision_level, media_kind, is_song, is_movie, date_modified, year,
            total_time_ms, track_number, track_count, disc_number, disc_count,
            genre_id, album_pid, artist_pid, composer_pid,
            title, artist, album, album_artist, composer,
            sort_title, sort_artist, sort_album, sort_album_artist, sort_composer,
            title_order, artist_order, album_order, genre_order, composer_order,
            album_artist_order, album_by_artist_order, series_name_order,
            in_songs_collection, sort_title_section, sort_artist_section, sort_album_section,
            sort_album_artist_section, genre_section
        ) VALUES (
            1002, 1, 2, 0, 1, 3786825600, 2008,
            15000.0, 1, 1, 1, 1,
            2, 21, 20, 0,
            'Big Buck Bunny', 'Blender Foundation', 'Open Movie (CC BY 3.0)', 'Blender Foundation', '',
            'Big Buck Bunny', 'Blender Foundation', 'Open Movie (CC BY 3.0)', 'Blender Foundation', '',
            200, 200, 200, 200, 0,
            200, 200, 0,
            0, 2, 2, 15,
            2, 1
        )
        """
    )
    con.executemany(
        "INSERT INTO avformat_info (item_pid, sub_id, audio_format, duration) VALUES (?, 0, 1, ?)",
        [(1001, 205000), (1002, 15000)],
    )
    con.execute(
        "INSERT INTO video_info (item_pid, has_alternate_audio, has_subtitles, has_closed_captions, season_number) VALUES (1002, 0, 0, 0, 0)"
    )
    con.execute(
        "INSERT INTO ext_item_view_membership (item_pid, movie_mbr, movie_rental_mbr) VALUES (1002, 1, 0)"
    )
    con.executemany(
        "INSERT INTO container (pid, distinguished_kind, name, name_order, parent_pid, media_kinds, is_hidden) VALUES (?, ?, ?, ?, 0, ?, ?)",
        [
            (100, 0, "iPod nano", 100, 3, 1),
            (101, 0, "Sample Music", 200, 1, 0),
        ],
    )
    con.executemany(
        "INSERT INTO item_to_container (item_pid, container_pid, physical_order) VALUES (?, ?, ?)",
        [(1001, 100, 0), (1002, 100, 1), (1001, 101, 0)],
    )
    # iOS 3.1.3 requires PRAGMA user_version = 8; iOS 4.2.1/4.3.5 use user_version = 11/12
    # (setting user_version = 10/11 with iOS 4 columns is accepted by both 4.2.1 & 4.3.5).
    if ios_major >= 4:
        con.execute("CREATE TABLE sort_map (name TEXT NOT NULL, name_order INTEGER, name_section INTEGER, sort_key BLOB NOT NULL, UNIQUE (name), UNIQUE (name_order))")
        sort_entries = [
            ("", 0, 27),
            ("Acoustic", 100, 1),
            ("Animation", 200, 1),
            ("Big Buck Bunny", 200, 2),
            ("Blender Foundation", 200, 2),
            ("Carefree", 100, 3),
            ("Incompetech (CC BY 4.0)", 100, 9),
            ("Kevin MacLeod", 100, 11),
            ("Open Movie (CC BY 3.0)", 200, 15),
        ]
        # name_order has a UNIQUE constraint in sort_map; assign distinct strictly increasing values
        for idx, (nm, _ord, sec) in enumerate(sort_entries, start=1):
            con.execute(
                "INSERT INTO sort_map (name, name_order, name_section, sort_key) VALUES (?, ?, ?, ?)",
                (nm, idx << 32, sec, nm.lower().encode("utf-8")),
            )
        con.execute("UPDATE item SET title_order_section=sort_title_section, artist_order_section=sort_artist_section, album_order_section=sort_album_section, album_artist_order_section=sort_album_artist_section, genre_order_section=genre_section, album_artist_pid=artist_pid")
        con.execute("UPDATE item_artist SET name_order_section=sort_name_section")
        con.execute("UPDATE album_artist SET name_order_section=sort_name_section")
        con.execute("UPDATE album SET name_order_section=sort_name_section")
        con.execute("UPDATE genre_map SET genre_order_section=genre_section")
    con.execute("PRAGMA user_version = 10" if ios_major >= 4 else "PRAGMA user_version = 8")
    con.commit()
    con.close()

    # 2. Locations.itdb
    loc_path = itlp_dir / "Locations.itdb"
    con = sqlite3.connect(str(loc_path))
    con.executescript(
        """
        CREATE TABLE base_location (id INTEGER PRIMARY KEY, path TEXT);
        CREATE TABLE location_kind_map (id INTEGER NOT NULL, kind TEXT NOT NULL, PRIMARY KEY (id), UNIQUE (kind));
        CREATE TABLE location (item_pid INTEGER NOT NULL, sub_id INTEGER NOT NULL DEFAULT 0, base_location_id INTEGER DEFAULT 0, location_type INTEGER DEFAULT 1179208773, location TEXT, extension INTEGER DEFAULT 0, kind_id INTEGER DEFAULT 0, date_created INTEGER DEFAULT 0, file_size INTEGER DEFAULT 0, file_creator INTEGER, file_type INTEGER, num_dir_levels_file INTEGER, num_dir_levels_lib INTEGER, PRIMARY KEY (item_pid, sub_id));
        """
    )
    con.execute("INSERT INTO base_location (id, path) VALUES (1, 'iTunes_Control/Music')")
    con.executemany(
        "INSERT INTO location_kind_map (id, kind) VALUES (?, ?)",
        [(1, "AAC audio file"), (2, "MPEG-4 video file")],
    )
    con.executemany(
        "INSERT INTO location (item_pid, sub_id, base_location_id, location_type, location, extension, kind_id, date_created, file_size) VALUES (?, 0, 1, 1179208773, ?, ?, ?, 3786825600, ?)",
        [
            (1001, "F00/CARE.m4a", 0x4D344120, 1, song_size),
            (1002, "F00/BUNN.m4v", 0x4D345620, 2, video_size),
        ],
    )
    con.commit()
    con.close()

    # 3. Dynamic.itdb
    dyn_path = itlp_dir / "Dynamic.itdb"
    con = sqlite3.connect(str(dyn_path))
    con.executescript(
        """
        CREATE TABLE item_stats (item_pid INTEGER PRIMARY KEY, has_been_played INTEGER DEFAULT 0, date_played INTEGER DEFAULT 0, play_count_user INTEGER DEFAULT 0, play_count_recent INTEGER DEFAULT 0, date_skipped INTEGER DEFAULT 0, skip_count_user INTEGER DEFAULT 0, skip_count_recent INTEGER DEFAULT 0, bookmark_time_ms REAL DEFAULT 0, bookmark_time_ms_common REAL DEFAULT 0, user_rating INTEGER DEFAULT 0, user_rating_common INTEGER DEFAULT 0, rental_expired INTEGER DEFAULT 0, deleted INTEGER DEFAULT 0, hidden INTEGER DEFAULT 0, has_changes INTEGER DEFAULT 0);
        CREATE TABLE rental_info (item_pid INTEGER PRIMARY KEY, is_demo INTEGER DEFAULT 0, rental_date_started INTEGER DEFAULT 0, rental_duration INTEGER DEFAULT 0, rental_playback_date_started INTEGER DEFAULT 0, rental_playback_duration INTEGER DEFAULT 0);
        CREATE TABLE ota_items (item_pid INTEGER PRIMARY KEY);
        CREATE TABLE ext_container (container_pid INTEGER PRIMARY KEY, filepath TEXT, is_ignored_syncing INTEGER DEFAULT 0, is_deleted INTEGER DEFAULT 0, orig_date_modified INTEGER DEFAULT 0, container_type INTEGER DEFAULT 0, is_save_needed INTEGER DEFAULT 0, is_saveable INTEGER DEFAULT 0, is_container_type_active_target INTEGER DEFAULT 0, is_src_remote INTEGER DEFAULT 0);
        CREATE TABLE container_ui (container_pid INTEGER PRIMARY KEY, play_order INTEGER DEFAULT 0, is_reversed INTEGER DEFAULT 0, album_field_order INTEGER DEFAULT 0, repeat_mode INTEGER DEFAULT 0, shuffle_items INTEGER DEFAULT 0, has_been_shuffled INTEGER DEFAULT 0);
        """
    )
    con.executemany(
        "INSERT INTO item_stats (item_pid) VALUES (?)",
        [(1001,), (1002,)],
    )
    con.commit()
    con.close()

    # 4. Extras.itdb & Genius.itdb (minimal valid SQLite tables)
    ext_path = itlp_dir / "Extras.itdb"
    con = sqlite3.connect(str(ext_path))
    con.executescript(
        """
        CREATE TABLE chapter (item_pid INTEGER PRIMARY KEY, data BLOB);
        CREATE TABLE lyrics (item_pid INTEGER PRIMARY KEY, checksum INTEGER, lyrics TEXT);
        CREATE TABLE db_schema_upgrade_info (user_version INTEGER, device_version INTEGER);
        """
    )
    if ios_major >= 4:
        con.execute("INSERT INTO db_schema_upgrade_info (user_version, device_version) VALUES (10, 10)")
    con.commit()
    con.close()

    gen_path = itlp_dir / "Genius.itdb"
    con = sqlite3.connect(str(gen_path))
    con.executescript(
        """
        CREATE TABLE genius_config (id INTEGER PRIMARY KEY, version INTEGER, default_num_results INTEGER, min_num_results INTEGER, data BLOB);
        CREATE TABLE genius_metadata (genius_id INTEGER PRIMARY KEY, version INTEGER, data BLOB);
        CREATE TABLE genius_similarities (genius_id INTEGER PRIMARY KEY, version INTEGER, data BLOB);
        """
    )
    con.commit()
    con.close()

    for f in itlp_dir.iterdir():
        if f.is_file():
            os.chmod(f, 0o666)

    # 5. DBTemp/ddd.itdbm (attached as 'ddd' by iOS 3/4 MusicLibrary on open!)
    dbtemp = itlp_dir / "DBTemp"
    dbtemp.mkdir(parents=True, exist_ok=True)
    os.chmod(dbtemp, 0o777)
    ddd_path = dbtemp / "ddd.itdbm"
    con = sqlite3.connect(str(ddd_path))
    con.executescript(
        """
        CREATE TABLE ota_items (item_pid INTEGER PRIMARY KEY);
        CREATE TABLE ext_container (container_pid INTEGER PRIMARY KEY, filepath TEXT, is_ignored_syncing INTEGER DEFAULT 0, is_deleted INTEGER DEFAULT 0, orig_date_modified INTEGER DEFAULT 0, container_type INTEGER DEFAULT 0, is_save_needed INTEGER DEFAULT 0, is_saveable INTEGER DEFAULT 0, is_container_type_active_target INTEGER DEFAULT 0, is_src_remote INTEGER DEFAULT 0);
        CREATE TABLE container_ui (container_pid INTEGER PRIMARY KEY, play_order INTEGER DEFAULT 0, is_reversed INTEGER DEFAULT 0, album_field_order INTEGER DEFAULT 0, repeat_mode INTEGER DEFAULT 0, shuffle_items INTEGER DEFAULT 0, has_been_shuffled INTEGER DEFAULT 0);
        """
    )
    con.commit()
    con.close()
    os.chmod(ddd_path, 0o666)


def build_ios510_medialibrary(ic_itunes: Path, song_size: int, video_size: int) -> None:
    """
    Create native iOS 5-10 SQLite MediaLibrary.sqlitedb seeded with Carefree.m4a
    (song) and BigBuckBunny.m4v (movie), preserving exact ML3 schema so iOS Music/Videos
    and macOS Finder / iTunes sync work seamlessly.
    """
    schema_file = SAMPLE_MEDIA_DIR / "ios6_ml_schema.sql"
    if not schema_file.is_file():
        return
    ml_path = ic_itunes / "MediaLibrary.sqlitedb"
    for suffix in ("", "-wal", "-shm", "-journal"):
        p = Path(str(ml_path) + suffix)
        if p.exists():
            p.unlink()

    con = sqlite3.connect(str(ml_path))
    con.execute("PRAGMA page_size = 4096")
    con.execute("PRAGMA journal_mode = WAL")
    con.execute("PRAGMA user_version = 1140117")

    vtabs = []
    cur_type = cur_name = ""
    buf = []
    for line in schema_file.read_text().splitlines():
        if line.startswith("-- "):
            parts = line[3:].split(" ", 1)
            cur_type = parts[0]
            cur_name = parts[1] if len(parts) > 1 else ""
            continue
        if not line.strip():
            continue
        buf.append(line)
        if line.rstrip().endswith(";"):
            stmt = "\n".join(buf).rstrip().rstrip(";")
            buf = []
            if "VIRTUAL TABLE" in stmt.upper():
                vtabs.append((cur_type or "table", cur_name, cur_name, stmt))
            else:
                con.execute(stmt)
    if vtabs:
        con.execute("PRAGMA writable_schema = ON")
        for t, n, tn, sql in vtabs:
            con.execute(
                "INSERT INTO sqlite_master(type, name, tbl_name, rootpage, sql) VALUES (?, ?, ?, 0, ?)",
                (t, n, tn, sql),
            )
        con.execute("PRAGMA writable_schema = OFF")

    con.executemany(
        "INSERT INTO _MLDatabaseProperties (key, value) VALUES (?, ?)",
        [
            ("OrderingLanguage", "en"),
            ("_UUID", "4E333100-CC00-4000-A000-000000000006"),
            ("hasStartedArtworkConversionFrom5570645To274006101Format", "1"),
            ("hasStartedArtworkConversionFrom556269864To19398952Format", "1"),
            ("hasStartedArtworkConversionFrom17826064To286261520Format", "1"),
        ],
    )
    con.executemany(
        "INSERT INTO base_location (base_location_id, path) VALUES (?, ?)",
        [(0, ""), (250, "iTunes_Control/Music")],
    )
    con.executemany(
        "INSERT INTO location_kind (location_kind_id, kind) VALUES (?, ?)",
        [(1, "AAC audio file"), (2, "MPEG-4 video file")],
    )
    con.execute(
        "INSERT INTO db_info (db_pid, primary_container_pid, media_folder_url, audio_language, subtitle_language) "
        "VALUES (1, 100, 'file://localhost/var/mobile/Media/', -1, -1)"
    )
    con.executemany(
        "INSERT INTO genre (genre_id, genre, representative_item_pid) VALUES (?, ?, ?)",
        [(1, "Acoustic", 1001), (2, "Animation", 1002)],
    )
    con.executemany(
        "INSERT INTO item_artist (item_artist_pid, item_artist, sort_item_artist, series_name, representative_item_pid) VALUES (?, ?, ?, '', ?)",
        [(201, "Kevin MacLeod", "Kevin MacLeod", 1001), (202, "Blender Foundation", "Blender Foundation", 1002)],
    )
    con.executemany(
        "INSERT INTO album_artist (album_artist_pid, album_artist, sort_album_artist, representative_item_pid) VALUES (?, ?, ?, ?)",
        [(301, "Kevin MacLeod", "Kevin MacLeod", 1001), (302, "Blender Foundation", "Blender Foundation", 1002)],
    )
    con.executemany(
        "INSERT INTO album (album_pid, album, sort_album, album_artist_pid, representative_item_pid) VALUES (?, ?, ?, ?, ?)",
        [
            (401, "Incompetech (CC BY 4.0)", "Incompetech (CC BY 4.0)", 301, 1001),
            (402, "Open Movie (CC BY 3.0)", "Open Movie (CC BY 3.0)", 302, 1002),
        ],
    )
    # media_type bitmask in ML3: 8 = Song (Music.app), 1024 = Music Video (Videos.app)
    con.executemany(
        "INSERT INTO item ("
        "item_pid, media_type, title_order, title_order_section, "
        "item_artist_pid, item_artist_order, item_artist_order_section, "
        "album_pid, album_order, album_order_section, "
        "album_artist_pid, album_artist_order, album_artist_order_section, "
        "genre_id, genre_order, genre_order_section, "
        "disc_number, track_number, location_kind_id, base_location_id"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1, 1, ?, 250)",
        [
            (1001, 8, 6 << 32, 3, 201, 8 << 32, 11, 401, 7 << 32, 9, 301, 8 << 32, 11, 1, 2 << 32, 1, 1),
            (1002, 1024, 4 << 32, 2, 202, 5 << 32, 2, 402, 9 << 32, 15, 302, 5 << 32, 2, 2, 3 << 32, 1, 2),
        ],
    )
    con.executemany(
        "INSERT INTO item_extra ("
        "item_pid, title, sort_title, disc_count, track_count, location_type, location, extension, "
        "date_created, date_modified, file_size, media_kind, year, total_time_ms, "
        "audio_format, sample_rate, duration, bit_rate, codec_type, format, has_video"
        ") VALUES (?, ?, ?, 1, 1, 1179208773, ?, ?, 3786825600, 3786825600, ?, ?, ?, ?, 1, 44100.0, ?, ?, ?, ?, ?)",
        [
            (1001, "Carefree", "Carefree", "F00/CARE.m4a", 0x4D344120, song_size, 1, 2014, 205000.0, 205000, 128, 0x61616320, "AAC audio file", 0),
            (1002, "Big Buck Bunny", "Big Buck Bunny", "F00/BUNN.m4v", 0x4D345620, video_size, 2, 2008, 15000.0, 15000, 380, 0x61616320, "MPEG-4 video file", 1),
        ],
    )
    con.executemany(
        "INSERT INTO container (container_pid, distinguished_kind, date_created, date_modified, name, name_order, parent_pid, media_kinds, is_hidden) "
        "VALUES (?, 0, 3786825600, 3786825600, ?, ?, 0, ?, ?)",
        [
            (100, "iPod nano", 100, 3, 1),
            (101, "Sample Music", 200, 1, 0),
        ],
    )
    con.executemany(
        "INSERT INTO container_items (container_pid, item_pid_data) VALUES (?, ?)",
        [
            (100, struct.pack("<QQ", 1001, 1002)),
            (101, struct.pack("<Q", 1001)),
        ],
    )
    sort_entries = [
        ("", 1, 27),
        ("Acoustic", 2, 1),
        ("Animation", 3, 1),
        ("Big Buck Bunny", 4, 2),
        ("Blender Foundation", 5, 2),
        ("Carefree", 6, 3),
        ("Incompetech (CC BY 4.0)", 7, 9),
        ("Kevin MacLeod", 8, 11),
        ("Open Movie (CC BY 3.0)", 9, 15),
    ]
    for nm, idx, sec in sort_entries:
        con.execute(
            "INSERT INTO sort_map (name, name_order, name_section, sort_key) VALUES (?, ?, ?, ?)",
            (nm, idx << 32, sec, nm.lower().encode("utf-8")),
        )
    con.executemany("INSERT INTO item_search (item_pid) VALUES (?)", [(1001,), (1002,)])
    con.executemany("INSERT INTO item_stats (item_pid) VALUES (?)", [(1001,), (1002,)])
    con.commit()
    con.execute("PRAGMA wal_checkpoint(TRUNCATE)")
    con.close()
    for suffix in ("", "-wal", "-shm"):
        p = Path(str(ml_path) + suffix)
        if p.exists():
            os.chmod(p, 0o666)


def configure_sync_and_media(root: Path, ios_major: int) -> None:
    """
    Configure Finder/iTunes sync daemons, Lockdown activation state,
    Bluetooth A2DP auto-routing, Voice Memos Recordings directory,
    and Creative Commons sample music + video with iTunesDB.
    """
    ld_dir = root / "System/Library/LaunchDaemons"

    # 1. Ensure lockdownd is enabled without overly restrictive Jetsam limits.
    #    On iOS 1-7 run at load; on 64 MiB DRAM iOS 8-10 keep OnDemand (launchd
    #    holds TCP 62078 socket open and spawns lockdownd the instant USB connects!).
    lockdown_pl = ld_dir / "com.apple.mobile.lockdown.plist"
    if lockdown_pl.exists():
        try:
            d = plistlib.loads(lockdown_pl.read_bytes())
            d["Disabled"] = False
            if ios_major >= 8:
                d["RunAtLoad"] = False
                d["OnDemand"] = True
                d.pop("KeepAlive", None)
            else:
                d["RunAtLoad"] = True
                d.pop("OnDemand", None)
            jp = dict(d.get("JetsamProperties", {}))
            if jp.get("JetsamMemoryLimit", 99999) < 8192:
                jp["JetsamMemoryLimit"] = 8192
            if jp:
                d["JetsamProperties"] = jp
            lockdown_pl.write_bytes(plistlib.dumps(d, fmt=plistlib.FMT_BINARY))
        except Exception as e:
            print(f"  [sync] warn updating lockdownd plist: {e}")

    # 2. Ensure fairplayd*, checkpointd, atc, medialibraryd are enabled & OnDemand
    #    (0 bytes RAM at idle, starts cleanly when Finder connects over USB!)
    for pl in list(ld_dir.glob("*.plist")):
        nm = pl.name
        if nm == "com.apple.mobile.lockdown.plist":
            continue
        if is_sync_daemon_plist(nm):
            try:
                d = plistlib.loads(pl.read_bytes())
                d["Disabled"] = False
                # Keep OnDemand=True for sync-only helpers so 64 MiB DRAM stays lean
                if nm.startswith("com.apple.fairplayd") or nm in (
                    "com.apple.mobilecheckpoint.checkpointd.plist",
                    "com.apple.atc.plist",
                    "com.apple.medialibraryd.plist",
                ):
                    d["OnDemand"] = True
                    d["RunAtLoad"] = False
                    d.pop("KeepAlive", None)
                    jp = dict(d.get("JetsamProperties", {}))
                    jp["JetsamMemoryLimit"] = max(int(jp.get("JetsamMemoryLimit", 0)), 12288)
                    d["JetsamProperties"] = jp
                pl.write_bytes(plistlib.dumps(d, fmt=plistlib.FMT_BINARY))
            except Exception as e:
                print(f"  [sync] warn updating {nm}: {e}")

    # 2a-pre. On iOS 3-6, mediaserverd/Celestial requires fairplayd MachService to decode
    #         local AAC/M4A files (on iOS 7-10 fairplayd is omitted to save 64 MiB DRAM).
    if 3 <= ios_major <= 6:
        usr_sbin = root / "usr/sbin"
        if usr_sbin.is_dir():
            for fp_bin in sorted(usr_sbin.glob("fairplayd*")):
                if not fp_bin.is_file():
                    continue
                pl_path = ld_dir / f"com.apple.{fp_bin.name}.plist"
                if not pl_path.exists():
                    fp_dict = {
                        "Label": f"com.apple.{fp_bin.name}",
                        "Disabled": False,
                        "OnDemand": True,
                        "RunAtLoad": False,
                        "ServiceIPC": True,
                        "UserName": "root",
                        "GroupName": "mobile",
                        "Program": f"/usr/sbin/{fp_bin.name}",
                        "MachServices": {
                            "com.apple.fairplayd": True,
                            "com.apple.fairplayd.versioned": True,
                            "com.apple.unfreed": {"HostSpecialPort": 17},
                        },
                        "JetsamProperties": {"JetsamMemoryLimit": 12288},
                    }
                    pl_path.write_bytes(plistlib.dumps(fp_dict, fmt=plistlib.FMT_BINARY))

    # 2a. On iOS 1, ensure mediaserverd & BTServer LaunchDaemon plists exist (run as root on iOS 1)
    if ios_major == 1:
        ms_pl = ld_dir / "com.apple.mediaserverd.plist"
        if (root / "usr/sbin/mediaserverd").exists():
            ms_dict = {
                "Label": "com.apple.mediaserverd",
                "OnDemand": False,
                "KeepAlive": True,
                "ProgramArguments": ["/usr/sbin/mediaserverd"],
                "MachServices": {
                    "com.apple.mediaserverd": {"ResetAtClose": True},
                    "com.apple.audio.AudioQueueServer": {"ResetAtClose": True},
                    "com.apple.audio.AURemoteIOServer": {"ResetAtClose": True},
                    "com.apple.coremedia.admin": {"ResetAtClose": True},
                },
            }
            ms_pl.write_bytes(plistlib.dumps(ms_dict, fmt=plistlib.FMT_BINARY))
        bt_pl = ld_dir / "com.apple.BTServer.plist"
        if (root / "usr/sbin/BTServer").exists():
            bt_dict = {
                "Label": "com.apple.BTServer",
                "Disabled": False,
                "RunAtLoad": True,
                "KeepAlive": {"SuccessfulExit": False},
                "ProgramArguments": ["/usr/sbin/BTServer"],
                "MachServices": {"com.apple.server.bluetooth": True},
            }
            bt_pl.write_bytes(plistlib.dumps(bt_dict, fmt=plistlib.FMT_BINARY))
        # iPhone OS 1 apps run as root and read Media under /var/root/Media
        root_media = root / "private/var/root/Media"
        if not root_media.exists() and not root_media.is_symlink():
            os.symlink("/private/var/mobile/Media", root_media)

    # 2b. On 64 MiB DRAM iOS 9-10, keep mediaserverd OnDemand so audio/mic work without boot RAM cost
    if ios_major >= 9:
        ms_pl = ld_dir / "com.apple.mediaserverd.plist"
        if ms_pl.exists():
            try:
                d = plistlib.loads(ms_pl.read_bytes())
                d["Disabled"] = False
                d["OnDemand"] = True
                d["RunAtLoad"] = False
                d.pop("KeepAlive", None)
                ms_pl.write_bytes(plistlib.dumps(d, fmt=plistlib.FMT_BINARY))
            except Exception as e:
                print(f"  [sync] warn updating mediaserverd plist: {e}")

    # 3. Merge Lockdown data_ark.plist so Finder sees Activated + ActivationStateAcknowledged
    ld_root = root / "private/var/root/Library/Lockdown"
    for sub in ("activation_records", "escrow_records", "pair_records"):
        (ld_root / sub).mkdir(parents=True, exist_ok=True)
    ark_path = ld_root / "data_ark.plist"
    ark: dict = {}
    if ark_path.exists():
        try:
            ark = plistlib.loads(ark_path.read_bytes())
        except Exception:
            ark = {}
    ark.setdefault("-ActivationState", "Activated")
    ark["-ActivationState"] = "Activated"
    ark["-ActivationStateAcknowledged"] = True
    ark["-BrickState"] = False
    ark.setdefault("-HostAttached", True)
    ark.setdefault("-DeviceName", "iPod nano")
    ark["com.apple.mobile.lockdown_cache-ActivationState"] = "Activated"
    ark["com.apple.mobile.lockdown_cache-ActivationStateAcknowledged"] = True
    ark_path.write_bytes(plistlib.dumps(ark, fmt=plistlib.FMT_BINARY))

    # 4. Ensure Voice Memos Recordings directory exists and is writable by mobile (501)
    rec_dir = root / "private/var/mobile/Media/Recordings"
    rec_dir.mkdir(parents=True, exist_ok=True)
    os.chmod(rec_dir, 0o777)

    # 5. Ensure Bluetooth A2DP automatic audio routing pref (CFNumber 1) on iOS 3-10
    if ios_major >= 3:
        va_bytes = plistlib.dumps({"AutoRouteToBluetoothA2DP": 1}, fmt=plistlib.FMT_BINARY)
        for pdir in (
            root / "private/var/mobile/Library/Preferences",
            root / "private/var/preferences",
            root / "Library/Preferences",
        ):
            pdir.mkdir(parents=True, exist_ok=True)
            (pdir / "com.apple.audio.virtualaudio.plist").write_bytes(va_bytes)

    # 6. Install Creative Commons sample music + video & Finder-compatible iTunesDB
    media_root = root / "private/var/mobile/Media"
    ic_root = media_root / "iTunes_Control"
    ic_itunes = ic_root / "iTunes"
    ic_music = ic_root / "Music"
    ic_device = ic_root / "Device"
    for d in (ic_root, ic_itunes, ic_music, ic_device):
        d.mkdir(parents=True, exist_ok=True)
        os.chmod(d, 0o777)
    for i in range(20):
        fd = ic_music / f"F{i:02d}"
        fd.mkdir(parents=True, exist_ok=True)
        os.chmod(fd, 0o777)

    song_src = SAMPLE_MEDIA_DIR / "Carefree.m4a"
    video_src = SAMPLE_MEDIA_DIR / "BigBuckBunny.m4v"
    if song_src.is_file() and video_src.is_file():
        song_dst = ic_music / "F00/CARE.m4a"
        video_dst = ic_music / "F00/BUNN.m4v"
        shutil.copyfile(song_src, song_dst)
        shutil.copyfile(video_src, video_dst)
        os.chmod(song_dst, 0o666)
        os.chmod(video_dst, 0o666)

        itdb_path = ic_itunes / "iTunesDB"
        itlp = ic_itunes / "iTunes Library.itlp"
        if ios_major in (1, 2):
            # iPhone OS 1.1.5 / 2.2.1 shipped no software AAC decoder in AudioCodecs
            # (only HW DSP AAC decoders), so provide a 15s 44.1 kHz 16-bit stereo PCM WAV.
            wav_dst = ic_music / "F00/CARE.wav"
            wav_ok = False
            try:
                import subprocess as _sp
                r = _sp.run(
                    ["ffmpeg", "-y", "-i", str(song_src), "-t", "15", "-ar", "44100", "-ac", "2", "-c:a", "pcm_s16le", str(wav_dst)],
                    stdout=_sp.DEVNULL, stderr=_sp.DEVNULL, check=False,
                )
                wav_ok = (r.returncode == 0 and wav_dst.is_file() and wav_dst.stat().st_size > 1000)
            except Exception:
                wav_ok = False
            if wav_ok:
                os.chmod(wav_dst, 0o666)
                itdb = build_sample_itunesdb(wav_dst.stat().st_size, video_dst.stat().st_size, wav_mode=True)
            else:
                itdb = build_sample_itunesdb(song_dst.stat().st_size, video_dst.stat().st_size, wav_mode=False)
            itdb_path.write_bytes(itdb)
            os.chmod(itdb_path, 0o666)
            if itlp.exists():
                shutil.rmtree(itlp, ignore_errors=True)
            db_desc = f"iTunesDB ({len(itdb)} B, {'WAV' if wav_ok else 'M4A'})"
        elif ios_major in (3, 4):
            # Do NOT leave a legacy binary iTunesDB on iOS 3/4: MusicLibrary detects it as a
            # changed dulcimer DB and wipes Library.itdb trying to reconvert it!
            if itdb_path.exists():
                itdb_path.unlink()
            cmds_ver = None
            sql_pl = root / "System/Library/Lockdown/SQLMusicLibraryPostProcessCommands.plist"
            if sql_pl.exists():
                try:
                    import re as _re
                    sd = plistlib.loads(sql_pl.read_bytes())
                    mc = sd.get("SQLCommands", {}).get("MarkITunesCommandsExecuted_CurrentVersion", "")
                    m = _re.search(r"iTunesCommandsExecuted'\s*,\s*'(\d+)'", str(mc))
                    if m:
                        cmds_ver = m.group(1)
                except Exception:
                    pass
            build_ios34_itlp(
                itlp,
                song_dst.stat().st_size,
                video_dst.stat().st_size,
                ios_major=ios_major,
                itunes_cmds_exec=cmds_ver,
            )
            db_desc = f"iTunes Library.itlp (SQLite uv={10 if ios_major >= 4 else 8}, cmds={cmds_ver})"
        else:
            if itdb_path.exists():
                itdb_path.unlink()
            if itlp.exists():
                shutil.rmtree(itlp, ignore_errors=True)
            build_ios510_medialibrary(ic_itunes, song_dst.stat().st_size, video_dst.stat().st_size)
            db_desc = "MediaLibrary.sqlitedb (ML3)"

        (ic_itunes / "iTunesPrefs").write_bytes(_make_itunes_prefs())
        os.chmod(ic_itunes / "iTunesPrefs", 0o666)

        sysinfo = ic_device / "SysInfo"
        if not sysinfo.exists():
            sysinfo.write_text(
                "ModelNumStr: MB531\n"
                "FirewireGuid: 0x000A270024A15B4E\n"
            )
            os.chmod(sysinfo, 0o666)

        print(
            f"  [media+sync] iOS {ios_major}: installed Carefree.m4a ({song_dst.stat().st_size // 1024} KiB), "
            f"BigBuckBunny.m4v ({video_dst.stat().st_size // 1024} KiB), {db_desc}, "
            f"Lockdown/FairPlay/Checkpoint/ATC sync state"
        )
    else:
        print(f"  [media+sync] note: sample media missing in {SAMPLE_MEDIA_DIR}, skipped iTunesDB")

    # 8. Ensure MediaToolbox.framework (Frameworks on iOS 6-10, PrivateFrameworks on iOS 5)
    #    and Library/Audio/Tunings have N72/N31 board symlinks pointing to the donor board's
    #    audio/routing config directory (N88/N81/N18/N90/N78/N41).
    for base_rel in (
        "System/Library/Frameworks/MediaToolbox.framework",
        "System/Library/PrivateFrameworks/MediaToolbox.framework",
        "Library/Audio/Tunings",
    ):
        bdir = root / base_rel
        if not bdir.is_dir():
            continue
        donor = None
        for cand in ("N88", "N81", "N18", "N78", "N90", "N41", "N42", "N48", "N49"):
            if (bdir / cand).is_dir():
                donor = cand
                break
        if donor:
            for alias in ("N72", "N31"):
                lp = bdir / alias
                if not lp.exists() and not lp.is_symlink():
                    os.symlink(donor, lp)
