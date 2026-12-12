cacert.pem: the CA certificates NamiReel gives curl when it checks for updates

The Brick Pro's stock firmware has no CA certificates (/etc/ssl/certs is empty), so
the app brings its own and passes this file to the device's curl (--cacert). It is
Mozilla's set of root certificates as curl's project extracts it:

  Source:    https://curl.se/ca/cacert.pem (https://curl.se/docs/caextract.html)
  Version:   "Certificate data from Mozilla as of: Thu Dec  3 04:12:02 2026 GMT",
             113 certificates
  SHA-256:   e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12
             (checked against https://curl.se/ca/cacert.pem.sha256 on 2026-12-11)
  Licence:   Mozilla Public License 2.0 (https://mozilla.org/MPL/2.0/), as the
             file's own header says

To refresh it, download both files again, check the SHA-256, replace cacert.pem,
and update the lines above. An update carries the new file to every Brick.
