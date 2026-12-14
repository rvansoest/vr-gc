#!/bin/sh
# Build vrbench.dol in the libogc2 container (needs docker or podman). Usage: ./build.sh [make-args]
set -e
cd "$(dirname "$0")"
# Is er een profiel (tools/pgo.sh), dan de release daarmee bouwen. Bij gewijzigde bronnen eerst 'make clean'.
case " $* " in
*" TEST=1 "* | *" PGO="* | *" clean "*) ;;
*) ! ls data/pgo/*.gcda >/dev/null 2>&1 || set -- "$@" PGO=use ;;
esac
case " $* " in
*" TEST=1 "*) IMAGE=${IMAGE:-docker.io/devkitpro/devkitppc:latest} ;;
*) IMAGE=${IMAGE:-ghcr.io/extremscorner/libogc2:latest} ;;
esac
if command -v docker >/dev/null 2>&1; then RT=docker; VOL="$PWD:/src"
elif command -v podman >/dev/null 2>&1; then RT=podman; VOL="$PWD:/src:Z"
else echo "Install docker or podman." >&2; exit 1; fi
# hetzelfde pad binnen en buiten de container: de namen van de profielbestanden hangen eraan
$RT run --rm -v "$VOL" -w /src "$IMAGE" make "$@"
# default.dol op de kaart is het startprogramma; dat start game.dol (zie README)
case " $* " in *" TEST=1 "*) ;; *) $RT run --rm -v "$VOL" -w /src/loader "$IMAGE" make ;; esac
