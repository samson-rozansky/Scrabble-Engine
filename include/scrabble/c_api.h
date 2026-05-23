#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ScrabbleGameHandle ScrabbleGameHandle;

/* Creates a two-player game using a newline-delimited lexicon file.
   The returned handle owns the C++ Lexicon/Game objects and must be destroyed
   with scrabble_destroy_game. */
ScrabbleGameHandle* scrabble_create_game(const char* lexicon_path, unsigned int seed,
                                         char* error_out, int error_out_len);
void scrabble_destroy_game(ScrabbleGameHandle* handle);

int scrabble_current_player(const ScrabbleGameHandle* handle);
int scrabble_game_over(const ScrabbleGameHandle* handle);
int scrabble_bag_remaining(const ScrabbleGameHandle* handle);
int scrabble_player_score(const ScrabbleGameHandle* handle, int player_index);
int scrabble_player_rack(const ScrabbleGameHandle* handle, int player_index, char* out, int out_len);

int scrabble_board_letter(const ScrabbleGameHandle* handle, int row, int col);
int scrabble_board_blank(const ScrabbleGameHandle* handle, int row, int col);
int scrabble_board_premium(const ScrabbleGameHandle* handle, int row, int col);

int scrabble_apply_play(ScrabbleGameHandle* handle, int row, int col, int direction,
                        const char* word, char* result_out, int result_out_len);
int scrabble_apply_exchange(ScrabbleGameHandle* handle, const char* tiles,
                            char* result_out, int result_out_len);
int scrabble_apply_pass(ScrabbleGameHandle* handle, char* result_out, int result_out_len);

/* Greedy bot helpers.
   They generate legal moves using the engine's stable ordering and apply the
   highest-scoring move, or pass when no move exists. These functions print
   search timing and top candidates to stdout for interactive performance
   inspection. */
int scrabble_apply_best_move(ScrabbleGameHandle* handle, int* score_out, char* result_out, int result_out_len);
int scrabble_apply_best_move_with_candidates(ScrabbleGameHandle* handle, int display_limit,
                                             int* score_out, int* candidate_count_out,
                                             char* result_out, int result_out_len,
                                             char* candidates_out, int candidates_out_len);

/* Serializes legal moves as newline-delimited rows:
   coord|direction|word|score|leave */
int scrabble_generate_moves(const ScrabbleGameHandle* handle, int limit, char* out, int out_len);

#ifdef __cplusplus
}
#endif
