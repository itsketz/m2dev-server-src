#!/usr/bin/env python3
"""[B4-05] (Server gestoppt) Eine gmlist-Zeile mit mAuthority = NULL anlegen (laut sql/common.sql erlaubt).
fixture.sh restore entfernt sie vor der naechsten Gruppe wieder."""
import m2t

m2t.sql("INSERT INTO gmlist (mAccount, mName, mContactIP, mServerIP, mAuthority) "
        "VALUES ('b405null', 'B405NULL', '', 'ALL', NULL)", 'common')
print('gmlist-Zeile mit mAuthority = NULL angelegt')
