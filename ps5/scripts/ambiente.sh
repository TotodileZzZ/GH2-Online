# Where everything is, for the other scripts (source it). Each one can be set
# in the environment before running them; these are the defaults.
PS5DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
FONTE=${GH2_FONTE:-$(dirname "$PS5DIR")}           # the PC source: this repository
W=${GH2_OBRA:-$HOME/gh2ps5}                        # the work folder: the edited copy and the builds
TRI=${PS5_TRIANGLE:-$HOME/ps5-plume-triangle}      # github.com/Nazky/ps5-plume-triangle, already built
FW=${GTA4_PS5:-$HOME/gta4-ps5}                     # github.com/elripalda/gta4-ps5
ISO=${GH2_ISO:-$PS5DIR/PPSA98604/PUT_DISC_HERE/Guitar Hero II.iso}  # your own disc, for the tests
S=$W/src; D=$W/deps
export PS5_PAYLOAD_SDK=${PS5_PAYLOAD_SDK:-$TRI/.deps/native/ps5-payload-sdk}
export CCACHE_DIR=${CCACHE_DIR:-$W/ccache}
