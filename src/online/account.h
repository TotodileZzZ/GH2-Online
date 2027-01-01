#pragma once

// Which account of our own leaderboards' service (servidor/) each profile is
// signed in as: whose its scores are. SIGN IN, from its menu, is all there is
// to it: the profile's name and a secret of its own made here go to the
// service, which hands back a session for the account that secret made there,
// or a new one's. Each profile has its own. The secret and the session are
// kept in state.ini, which stays on this machine (save.bin travels with a
// copied save). GHClassic's own service is never asked anything.
//
// All of it is called on the game's thread.

#include <cstdint>
#include <optional>
#include <string>

namespace gh2::account
{
    // What a signed-in profile holds.
    struct Linked
    {
        std::string token;   // the session, sent as the bearer
        std::string pid;     // the player's public id on the boards
        int number = 0;      // and their public number
        std::string name;    // the name the service has for them
    };

    std::optional<Linked> linked(int profile);
    // Signed out of the service on this profile (its session is forgotten).
    void unlink(int profile);

    // Whether to ask this profile to sign in: once ever, and once more each
    // time the service, not the player, signs it out.
    bool ask(int profile);
    void setAsk(int profile, bool ask);
    bool anySignedIn();
    // The service's name for this player, which its profile takes unless it is
    // no longer called `was`, as it was when the service was asked.
    void adoptName(const std::string &pid, const std::string &was, const std::string &name);

    // A new session for this player in place of one getting old.
    void renew(const std::string &pid, const std::string &token);

    // The profile deleted: signed out, and the next one there makes an account
    // of its own.
    void forget(int profile);

    // Whether the settings name a service (board_url), and its address: the
    // first of them to answer. GHC_BOARD_URL goes before them.
    bool hasService();
    std::string serviceUrl();

    // Changes when the SIGN IN row should be drawn again.
    uint32_t version();
    // The SIGN IN row's text for the profile as things stand.
    std::string rowText(int profile);
    // Its press: signs in if the profile is not, cancels a sign-in under way,
    // and signs out if pressed twice within a few seconds.
    void press(int profile);
}
