#include "stdafx.h"
#include "bpm_rpcn.h"
#include "bpm_list_page.h"
#include "bpm_window.h"

#include "Emu/NP/rpcn_client.h"
#include "Emu/NP/rpcn_config.h"
#include "Emu/NP/ip_address.h"

#include <QCoreApplication>

bool validate_rpcn_username(std::string_view username);
bool validate_email(std::string_view email);
bool validate_token(std::string_view token);
std::string derive_password(std::string_view user_password);

namespace np
{
	struct player_history
	{
		u64 timestamp{};
		std::set<std::string> communication_ids;
		std::string description;
	};

	std::map<std::string, player_history> load_players_history();
}

LOG_CHANNEL(gui_log, "GUI");

namespace bpm
{
	static QString tr_bpm(const char* text)
	{
		return QCoreApplication::translate("bpm", text);
	}

	static int wrap(int value, int count)
	{
		return count <= 0 ? 0 : ((value % count) + count) % count;
	}

	struct rpcn_result
	{
		QString error;
		QString info;
	};

	static std::shared_ptr<rpcn::rpcn_client> connect_rpcn(QString& error, bool authenticate)
	{
		const auto rpcn = rpcn::rpcn_client::get_instance(0);

		if (const auto result = rpcn->wait_for_connection(); result != rpcn::rpcn_state::failure_no_failure)
		{
			error = tr_bpm("Failed to connect to RPCN server:\n%0").arg(QString::fromStdString(rpcn::rpcn_state_to_string(result)));
			return nullptr;
		}

		if (authenticate)
		{
			if (const auto result = rpcn->wait_for_authentified(); result != rpcn::rpcn_state::failure_no_failure)
			{
				error = tr_bpm("Failed to authentify to RPCN:\n%0").arg(QString::fromStdString(rpcn::rpcn_state_to_string(result)));
				return nullptr;
			}
		}

		return rpcn;
	}

	static void show_result(window& win, const QString& title, const rpcn_result& result, std::function<void()> on_success = nullptr)
	{
		if (!result.error.isEmpty())
		{
			win.show_message(title, result.error, true);
			return;
		}

		if (!result.info.isEmpty())
		{
			win.show_message(title, result.info, false, std::move(on_success));
		}
		else if (on_success)
		{
			on_success();
		}
	}

	static void ask_password(window& win, const QString& title, const QString& description, std::function<void(const std::string&)> done)
	{
		win.ask_text({
			.title = title,
			.description = description,
			.password = true,
			.max_length = 128,
			.validate = [](const QString& text) -> QString { return text.isEmpty() ? tr_bpm("You need to enter a password!") : QString(); },
			.accepted = [&win, title, done = std::move(done)](const QString& first)
			{
				win.ask_text({
					.title = title,
					.description = tr_bpm("Please enter the password again."),
					.password = true,
					.max_length = 128,
					.validate = [first](const QString& text) -> QString { return text != first ? tr_bpm("The two passwords you entered don't match!") : QString(); },
					.accepted = [done](const QString& text) { done(derive_password(text.toStdString())); },
				});
			},
		});
	}

	static void ask_username(window& win, const QString& title, const QString& description, const QString& initial, std::function<void(const std::string&)> done)
	{
		win.ask_text({
			.title = title,
			.description = description,
			.text = initial,
			.max_length = 16,
			.validate = [](const QString& text) -> QString
			{
				return validate_rpcn_username(text.toStdString()) ? QString() : tr_bpm("Username must be between 3 and 16 characters and can only contain '-', '_' or alphanumeric characters.");
			},
			.accepted = [done = std::move(done)](const QString& text) { done(text.toStdString()); },
		});
	}

	static void ask_email(window& win, const QString& title, const QString& description, std::function<void(const std::string&)> done)
	{
		win.ask_text({
			.title = title,
			.description = description,
			.max_length = 256,
			.validate = [](const QString& text) -> QString { return validate_email(text.toStdString()) ? QString() : tr_bpm("This is not a valid email address."); },
			.accepted = [&win, title, done = std::move(done)](const QString& first)
			{
				win.ask_text({
					.title = title,
					.description = tr_bpm("Please enter the email address again."),
					.max_length = 256,
					.validate = [first](const QString& text) -> QString { return text != first ? tr_bpm("The two emails you entered don't match!") : QString(); },
					.accepted = [done](const QString& text) { done(text.toStdString()); },
				});
			},
		});
	}

	static void ask_token(window& win, const QString& title, const QString& description, bool allow_empty, std::function<void(const std::string&)> done)
	{
		win.ask_text({
			.title = title,
			.description = description,
			.max_length = 16,
			.validate = [allow_empty](const QString& text) -> QString
			{
				if (text.isEmpty() && allow_empty) return {};
				return validate_token(text.toUpper().toStdString()) ? QString() : tr_bpm("The token you have received should be 16 characters long and contain only 0-9 A-F.");
			},
			.accepted = [done = std::move(done)](const QString& text) { done(text.toUpper().toStdString()); },
		});
	}

	static void create_account(window& win)
	{
		ask_username(win, tr_bpm("RPCN: Account Creation"), tr_bpm("Please enter your username.\n\nNote that these restrictions apply:\n- Username must be between 3 and 16 characters\n- Username can only contain a-z A-Z 0-9 '-' '_'\n- Username is case sensitive"), {},
			[&win](const std::string& username)
		{
			ask_password(win, tr_bpm("RPCN: Account Creation"), tr_bpm("Please choose your password."), [&win, username](const std::string& password)
			{
				ask_email(win, tr_bpm("RPCN: Account Creation"), tr_bpm("An email address is required, please note:\n- A valid email is needed to receive the token that validates your account.\n- Your email won't be used for anything beyond sending you this token or the password reset token."),
					[&win, username, password](const std::string& email)
				{
					win.ask(tr_bpm("RPCN: Account Creation"), tr_bpm("You are about to create an account with:\n- Username: %0\n- Email: %1\n\nIs this correct?").arg(QString::fromStdString(username)).arg(QString::fromStdString(email)), tr_bpm("Create"),
						[&win, username, password, email]()
					{
						win.run_async<rpcn_result>(tr_bpm("Creating your account..."), [username, password, email]()
						{
							rpcn_result result;
							const auto rpcn = connect_rpcn(result.error, false);
							if (!rpcn) return result;

							if (const auto error = rpcn->create_user(username, password, username, "https://rpcs3.net/cdn/netplay/DefaultAvatar.png", email); error != rpcn::ErrorType::NoError)
							{
								QString message;
								switch (error)
								{
								case rpcn::ErrorType::CreationExistingUsername: message = tr_bpm("An account with that username already exists!"); break;
								case rpcn::ErrorType::CreationBannedEmailProvider: message = tr_bpm("This email provider is banned!"); break;
								case rpcn::ErrorType::CreationExistingEmail: message = tr_bpm("An account with that email already exists!"); break;
								case rpcn::ErrorType::CreationError: message = tr_bpm("Unknown creation error!"); break;
								default: message = tr_bpm("Unknown error"); break;
								}
								result.error = tr_bpm("Failed to create the account:\n%0").arg(message);
							}

							return result;
						}, [&win, username, password](rpcn_result result)
						{
							if (!result.error.isEmpty())
							{
								show_result(win, tr_bpm("Error Creating Account!"), result);
								return;
							}

							g_cfg_rpcn.set_npid(username);
							g_cfg_rpcn.set_password(password);
							g_cfg_rpcn.save();

							ask_token(win, tr_bpm("Account Created"), tr_bpm("Your account has been created successfully!\nYour account authentification was saved.\nNow all you need is to enter the token that was sent to your email.\nYou can skip this step by leaving it empty and entering it later."), true,
								[](const std::string& token)
							{
								if (!token.empty())
								{
									g_cfg_rpcn.set_token(token);
									g_cfg_rpcn.save();
								}
							});
						});
					});
				});
			});
		});
	}

	static void reset_password(window& win, const std::string& username)
	{
		ask_token(win, tr_bpm("RPCN: Change Password"), tr_bpm("Please enter the password reset token you received:"), false, [&win, username](const std::string& token)
		{
			ask_password(win, tr_bpm("RPCN: Change Password"), tr_bpm("Please enter your new password:"), [&win, username, token](const std::string& password)
			{
				win.run_async<rpcn_result>(tr_bpm("Changing your password..."), [username, token, password]()
				{
					rpcn_result result;
					const auto rpcn = connect_rpcn(result.error, false);
					if (!rpcn) return result;

					if (const auto error = rpcn->reset_password(username, token, password); error != rpcn::ErrorType::NoError)
					{
						QString message;
						switch (error)
						{
						case rpcn::ErrorType::Invalid: message = tr_bpm("The server has no email verification and doesn't support password changes!"); break;
						case rpcn::ErrorType::DbFail: message = tr_bpm("A database related error happened on the server!"); break;
						case rpcn::ErrorType::TooSoon: message = tr_bpm("You can only ask for a reset password token once every 24 hours!"); break;
						case rpcn::ErrorType::EmailFail: message = tr_bpm("The mail couldn't be sent successfully!"); break;
						case rpcn::ErrorType::LoginError: message = tr_bpm("The username/token pair is invalid!"); break;
						default: message = tr_bpm("Unknown error"); break;
						}
						result.error = tr_bpm("Failed to change the password:\n%0").arg(message);
						return result;
					}

					result.info = tr_bpm("Your password has been successfully changed!");
					return result;
				}, [&win, password](rpcn_result result)
				{
					if (result.error.isEmpty())
					{
						g_cfg_rpcn.set_password(password);
						g_cfg_rpcn.save();
					}

					show_result(win, tr_bpm("RPCN: Change Password"), result);
				});
			});
		});
	}

	static void change_password(window& win)
	{
		ask_username(win, tr_bpm("RPCN: Change Password"), tr_bpm("Please confirm your username:"), QString::fromStdString(g_cfg_rpcn.get_npid()), [&win](const std::string& username)
		{
			std::vector<dialog_button> buttons;
			buttons.push_back({ tr_bpm("Cancel"), nullptr });
			buttons.push_back({ tr_bpm("No"), [&win, username]()
			{
				ask_email(win, tr_bpm("RPCN: Change Password"), tr_bpm("Please enter the email you used to create the account:"), [&win, username](const std::string& email)
				{
					win.run_async<rpcn_result>(tr_bpm("Sending the password reset token..."), [username, email]()
					{
						rpcn_result result;
						const auto rpcn = connect_rpcn(result.error, false);
						if (!rpcn) return result;

						if (const auto error = rpcn->send_reset_token(username, email); error != rpcn::ErrorType::NoError)
						{
							QString message;
							switch (error)
							{
							case rpcn::ErrorType::Invalid: message = tr_bpm("The server has no email verification and doesn't support password changes!"); break;
							case rpcn::ErrorType::DbFail: message = tr_bpm("A database related error happened on the server!"); break;
							case rpcn::ErrorType::TooSoon: message = tr_bpm("You can only ask for a reset password token once every 24 hours!"); break;
							case rpcn::ErrorType::EmailFail: message = tr_bpm("The mail couldn't be sent successfully!"); break;
							case rpcn::ErrorType::LoginError: message = tr_bpm("The username/email pair is invalid!"); break;
							default: message = tr_bpm("Unknown error!"); break;
							}
							result.error = tr_bpm("Failed to send the password reset token:\n%0").arg(message);
							return result;
						}

						result.info = tr_bpm("The reset password token has successfully been sent!");
						return result;
					}, [&win, username](rpcn_result result)
					{
						show_result(win, tr_bpm("Password Reset Token"), result, [&win, username]() { reset_password(win, username); });
					});
				});
			} });
			buttons.push_back({ tr_bpm("Yes"), [&win, username]() { reset_password(win, username); } });

			win.push_page(std::make_unique<message_dialog>(win, tr_bpm("RPCN: Change Password"),
				tr_bpm("Do you already have a reset password token?\nNote that the reset password token is different from the email verification token."), std::move(buttons), 0));
		});
	}

	std::unique_ptr<page> make_rpcn_page(window& win)
	{
		g_cfg_rpcn.load();

		auto page = std::make_unique<list_page>(win, tr_bpm("RPCN"), tr_bpm("Online play"));

		page->set_builder([&win]()
		{
			std::vector<list_item> items;

			items.push_back({ .label = tr_bpm("Server"), .is_header = true });

			{
				list_item item;
				item.label = tr_bpm("Server");
				item.description = tr_bpm("The RPCN server used for online play.");
				item.value = []()
				{
					const std::string host = g_cfg_rpcn.get_host();
					for (const auto& [desc, h] : g_cfg_rpcn.get_hosts())
					{
						if (h == host) return QString::fromStdString(desc);
					}
					return QString::fromStdString(host);
				};
				item.change = [](int dir)
				{
					const auto hosts = g_cfg_rpcn.get_hosts();
					if (hosts.empty()) return;

					const std::string host = g_cfg_rpcn.get_host();
					int index = 0;
					for (usz i = 0; i < hosts.size(); i++)
					{
						if (hosts[i].second == host) index = static_cast<int>(i);
					}

					g_cfg_rpcn.set_host(hosts[wrap(index + dir, static_cast<int>(hosts.size()))].second);
					g_cfg_rpcn.save();

					np::is_ipv6_supported(np::IPV6_SUPPORT::IPV6_UNKNOWN);
				};
				make_dropdown(item, []()
				{
					std::vector<QString> names;
					for (const auto& [desc, h] : g_cfg_rpcn.get_hosts()) names.push_back(QString::fromStdString(desc));
					return names;
				}, []()
				{
					const auto hosts = g_cfg_rpcn.get_hosts();
					const std::string host = g_cfg_rpcn.get_host();
					for (usz i = 0; i < hosts.size(); i++)
					{
						if (hosts[i].second == host) return static_cast<int>(i);
					}
					return 0;
				});
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Add server...");
				item.activate = [&win]()
				{
					win.ask_text({
						.title = tr_bpm("Add Server"),
						.description = tr_bpm("Description of the server:"),
						.max_length = 64,
						.validate = [](const QString& text) -> QString { return text.trimmed().isEmpty() ? tr_bpm("The description can't be empty.") : QString(); },
						.accepted = [&win](const QString& description)
						{
							win.ask_text({
								.title = tr_bpm("Add Server"),
								.description = tr_bpm("Host of the server (e.g. np.rpcs3.net):"),
								.max_length = 256,
								.validate = [](const QString& text) -> QString { return text.trimmed().isEmpty() ? tr_bpm("The host can't be empty.") : QString(); },
								.accepted = [&win, description](const QString& host)
								{
									if (!g_cfg_rpcn.add_host(description.trimmed().toStdString(), host.trimmed().toStdString()))
									{
										win.show_message(tr_bpm("Existing Server"), tr_bpm("You already have a server with this description & hostname in the list."), true);
										return;
									}

									g_cfg_rpcn.save();
								},
							});
						},
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Remove server");
				item.is_danger = true;
				item.activate = [&win]()
				{
					const std::string host = g_cfg_rpcn.get_host();

					for (const auto& [desc, h] : g_cfg_rpcn.get_hosts())
					{
						if (h != host) continue;

						win.ask(tr_bpm("Remove Server"), tr_bpm("Remove the server \"%0\" (%1)?").arg(QString::fromStdString(desc)).arg(QString::fromStdString(h)), tr_bpm("Remove"), [desc, h]()
						{
							g_cfg_rpcn.del_host(desc, h);
							g_cfg_rpcn.save();
							g_cfg_rpcn.load();
						}, true);
						return;
					}
				};
				items.push_back(std::move(item));
			}

			items.push_back({ .label = tr_bpm("Account"), .is_header = true });

			{
				list_item item;
				item.label = tr_bpm("Username");
				item.description = tr_bpm("The username (NPID) of your RPCN account.");
				item.value = []()
				{
					const std::string npid = g_cfg_rpcn.get_npid();
					return npid.empty() ? QStringLiteral("-") : QString::fromStdString(npid);
				};
				item.activate = [&win]()
				{
					ask_username(win, tr_bpm("RPCN: Username"), tr_bpm("Username of your RPCN account:"), QString::fromStdString(g_cfg_rpcn.get_npid()), [](const std::string& username)
					{
						g_cfg_rpcn.set_npid(username);
						g_cfg_rpcn.save();
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Password");
				item.value = []() { return g_cfg_rpcn.get_password().empty() ? tr_bpm("Not set") : tr_bpm("Saved"); };
				item.activate = [&win]()
				{
					ask_password(win, tr_bpm("RPCN: Password"), tr_bpm("Please enter your password:"), [&win](const std::string& password)
					{
						g_cfg_rpcn.set_password(password);
						g_cfg_rpcn.save();
						win.show_message(tr_bpm("RPCN Password Saved"), tr_bpm("Your password was saved successfully!"));
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Token");
				item.description = tr_bpm("The token you received by email when you created your account.");
				item.value = []()
				{
					const std::string token = g_cfg_rpcn.get_token();
					return token.empty() ? tr_bpm("Not set") : QString::fromStdString(token);
				};
				item.activate = [&win]()
				{
					ask_token(win, tr_bpm("RPCN: Token"), tr_bpm("The token you have received by email:"), true, [](const std::string& token)
					{
						g_cfg_rpcn.set_token(token);
						g_cfg_rpcn.save();
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Create account");
				item.description = tr_bpm("Creates a new RPCN account. You need a valid email address to receive the token that activates the account.");
				item.activate = [&win]() { create_account(win); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Test account");
				item.description = tr_bpm("Logs in to the server to check your account.");
				item.activate = [&win]()
				{
					win.run_async<rpcn_result>(tr_bpm("Connecting to RPCN..."), []()
					{
						rpcn_result result;
						if (connect_rpcn(result.error, true))
						{
							result.info = tr_bpm("Your account is valid!");
						}
						return result;
					}, [&win](rpcn_result result) { show_result(win, tr_bpm("RPCN Account"), result); });
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Resend token");
				item.description = tr_bpm("Sends the token that activates your account to your email address again.");
				item.activate = [&win]()
				{
					const std::string npid = g_cfg_rpcn.get_npid();
					const std::string password = g_cfg_rpcn.get_password();

					if (npid.empty() || password.empty())
					{
						win.show_message(tr_bpm("Missing Input"), tr_bpm("You need to enter a username and a password!"), true);
						return;
					}

					win.run_async<rpcn_result>(tr_bpm("Sending the token..."), [npid, password]()
					{
						rpcn_result result;
						const auto rpcn = connect_rpcn(result.error, false);
						if (!rpcn) return result;

						if (const auto error = rpcn->resend_token(npid, password); error != rpcn::ErrorType::NoError)
						{
							QString message;
							switch (error)
							{
							case rpcn::ErrorType::Invalid: message = tr_bpm("The server has no email verification and doesn't need a token!"); break;
							case rpcn::ErrorType::DbFail: message = tr_bpm("A database related error happened on the server!"); break;
							case rpcn::ErrorType::TooSoon: message = tr_bpm("You can only ask for a token mail once every 24 hours!"); break;
							case rpcn::ErrorType::EmailFail: message = tr_bpm("The mail couldn't be sent successfully!"); break;
							case rpcn::ErrorType::LoginError: message = tr_bpm("The username/password pair is invalid!"); break;
							default: message = tr_bpm("Unknown error"); break;
							}
							result.error = tr_bpm("Failed to send the token:\n%0").arg(message);
							return result;
						}

						result.info = tr_bpm("Your token was successfully resent to the email associated with your account!");
						return result;
					}, [&win](rpcn_result result) { show_result(win, tr_bpm("Resend Token"), result); });
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Change password");
				item.description = tr_bpm("Changes your password with a password reset token that is sent to your email address.");
				item.activate = [&win]() { change_password(win); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = tr_bpm("Delete account");
				item.description = tr_bpm("Deleting your account will blacklist your username and email for 3 months.");
				item.is_danger = true;
				item.activate = [&win]()
				{
					const QString npid = QString::fromStdString(g_cfg_rpcn.get_npid());

					if (npid.isEmpty() || g_cfg_rpcn.get_password().empty())
					{
						win.show_message(tr_bpm("Account Not Configured"), tr_bpm("Please configure your account in the settings before deleting it."), true);
						return;
					}

					win.ask_text({
						.title = tr_bpm("Confirm Account Deletion"),
						.description = tr_bpm("Are you sure you want to delete RPCN account \"%0\"?\n\nImportant:\nDeleting your account will blacklist your username and email for 3 months.\nTo confirm, type your username.").arg(npid),
						.max_length = 16,
						.validate = [npid](const QString& text) -> QString { return text != npid ? tr_bpm("The username doesn't match.") : QString(); },
						.accepted = [&win](const QString&)
						{
							win.run_async<rpcn_result>(tr_bpm("Deleting your account..."), []()
							{
								rpcn_result result;
								const auto rpcn = connect_rpcn(result.error, false);
								if (!rpcn) return result;

								if (const auto error = rpcn->delete_account(); error != rpcn::ErrorType::NoError)
								{
									QString message;
									switch (error)
									{
									case rpcn::ErrorType::LoginError: message = tr_bpm("Invalid login or password."); break;
									case rpcn::ErrorType::LoginAlreadyLoggedIn: message = tr_bpm("Cannot delete a currently logged-in account."); break;
									default: message = tr_bpm("An unknown error occurred."); break;
									}
									result.error = tr_bpm("Failed to delete the account:\n%0").arg(message);
									return result;
								}

								result.info = tr_bpm("Your account has been successfully deleted.");
								return result;
							}, [&win](rpcn_result result) { show_result(win, tr_bpm("Delete Account"), result); });
						},
					});
				};
				items.push_back(std::move(item));
			}

			items.push_back({ .label = tr_bpm("Friends"), .is_header = true });

			{
				list_item item;
				item.label = tr_bpm("Friends");
				item.description = tr_bpm("Your friends, friend requests, blocked users and the players you met recently.");
				item.opens_page = true;
				item.activate = [&win]() { win.push_page(make_rpcn_friends_page(win)); };
				items.push_back(std::move(item));
			}

			return items;
		});

		return page;
	}

	// Friends
	struct friends_state
	{
		bool loaded = false;
		QString error;
		std::vector<std::pair<std::string, rpcn::friend_online_data>> friends;
		std::vector<std::string> requests_received;
		std::vector<std::string> requests_sent;
		std::vector<std::string> blocked;
		std::vector<std::pair<std::string, std::string>> history; // name, description
	};

	struct friends_ctx
	{
		std::shared_ptr<friends_state> data = std::make_shared<friends_state>();
		bool alive = true; // False once the page was closed
	};

	static std::shared_ptr<friends_state> fetch_friends()
	{
		auto state = std::make_shared<friends_state>();
		const auto rpcn = connect_rpcn(state->error, true);

		if (!rpcn)
		{
			return state;
		}

		rpcn::friend_data data;
		rpcn->get_friends(data);

		for (auto& [name, online] : data.friends)
		{
			state->friends.emplace_back(name, online);
		}

		state->requests_received.assign(data.requests_received.begin(), data.requests_received.end());
		state->requests_sent.assign(data.requests_sent.begin(), data.requests_sent.end());
		state->blocked.assign(data.blocked.begin(), data.blocked.end());

		std::map<u64, std::pair<std::string, std::string>, std::greater<u64>> sorted;
		for (auto& [name, info] : np::load_players_history())
		{
			if (!data.friends.contains(name) && !data.requests_sent.contains(name) && !data.requests_received.contains(name))
			{
				sorted.emplace(info.timestamp, std::make_pair(name, info.description));
			}
		}

		for (auto& [time, entry] : sorted)
		{
			state->history.push_back(std::move(entry));
		}

		state->loaded = true;
		return state;
	}

	static void friend_action(window& win, list_page* page, std::shared_ptr<friends_ctx> state, const QString& busy, std::function<QString(rpcn::rpcn_client&)> action)
	{
		win.run_async<rpcn_result>(busy, [action = std::move(action)]()
		{
			rpcn_result result;
			const auto rpcn = connect_rpcn(result.error, true);
			if (rpcn) result.error = action(*rpcn);
			return result;
		}, [&win, page, state](rpcn_result result)
		{
			if (!result.error.isEmpty())
			{
				win.show_message(tr_bpm("RPCN"), result.error, true);
			}

			// Reload the lists
			win.run_async<std::shared_ptr<friends_state>>(tr_bpm("Loading friends..."), []() { return fetch_friends(); }, [page, state](std::shared_ptr<friends_state> s)
			{
				state->data = std::move(s);
				if (state->alive) page->rebuild();
			});
		});
	}

	static QString add_friend_error(rpcn::rpcn_client& rpcn, const std::string& name)
	{
		const auto error = rpcn.add_friend(name);

		if (!error)
		{
			return tr_bpm("An error occurred while trying to send the friend request.");
		}

		switch (*error)
		{
		case rpcn::ErrorType::NoError: return {};
		case rpcn::ErrorType::NotFound: return tr_bpm("User \"%0\" was not found.").arg(QString::fromStdString(name));
		case rpcn::ErrorType::AlreadyFriend: return tr_bpm("You are already friends with \"%0\".").arg(QString::fromStdString(name));
		case rpcn::ErrorType::Blocked: return tr_bpm("You or the other user have the other blocked.");
		default: return tr_bpm("An unknown error occurred.");
		}
	}

	std::unique_ptr<page> make_rpcn_friends_page(window& win)
	{
		auto page = std::make_unique<list_page>(win, tr_bpm("Friends"), QString::fromStdString(g_cfg_rpcn.get_npid()));
		list_page* raw = page.get();

		auto state = std::make_shared<friends_ctx>();
		page->set_on_close([state]() { state->alive = false; });

		page->set_empty_text(tr_bpm("Loading friends..."));
		page->set_builder([&win, raw, state]()
		{
			std::vector<list_item> items;
			const friends_state& s = *state->data;

			if (!s.loaded)
			{
				if (!s.error.isEmpty())
				{
					items.push_back({ .label = tr_bpm("Could not load your friends"), .description = s.error });
				}
				return items;
			}

			items.push_back({ .label = tr_bpm("Friends (%0)").arg(s.friends.size()), .is_header = true });

			for (const auto& [name, data] : s.friends)
			{
				list_item item;
				item.label = QString::fromStdString(name);
				item.value = [online = data.online, title = QString::fromStdString(data.pr_title)]()
				{
					if (!online) return tr_bpm("Offline");
					return title.isEmpty() ? tr_bpm("Online") : tr_bpm("Playing %0").arg(title);
				};
				item.activate = [&win, raw, state, name]()
				{
					win.ask(QString::fromStdString(name), tr_bpm("Remove %0 from your friends?").arg(QString::fromStdString(name)), tr_bpm("Remove Friend"), [&win, raw, state, name]()
					{
						friend_action(win, raw, state, tr_bpm("Removing friend..."), [name](rpcn::rpcn_client& rpcn)
						{
							return rpcn.remove_friend(name) ? QString() : tr_bpm("An error occurred while trying to remove a friend!");
						});
					}, true);
				};
				items.push_back(std::move(item));
			}

			if (!s.requests_received.empty())
			{
				items.push_back({ .label = tr_bpm("Friend requests"), .is_header = true });

				for (const std::string& name : s.requests_received)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.value = []() { return tr_bpm("Wants to be your friend"); };
					item.activate = [&win, raw, state, name]()
					{
						std::vector<dialog_button> buttons;
						buttons.push_back({ tr_bpm("Cancel"), nullptr });
						buttons.push_back({ tr_bpm("Reject"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, tr_bpm("Rejecting request..."), [name](rpcn::rpcn_client& rpcn)
							{
								return rpcn.remove_friend(name) ? QString() : tr_bpm("An error occurred while trying to reject the friend request!");
							});
						}, button_style::danger });
						buttons.push_back({ tr_bpm("Accept"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, tr_bpm("Accepting request..."), [name](rpcn::rpcn_client& rpcn) { return add_friend_error(rpcn, name); });
						}, button_style::primary });

						win.push_page(std::make_unique<message_dialog>(win, QString::fromStdString(name), tr_bpm("%0 wants to be your friend.").arg(QString::fromStdString(name)), std::move(buttons), 0));
					};
					items.push_back(std::move(item));
				}
			}

			if (!s.requests_sent.empty())
			{
				items.push_back({ .label = tr_bpm("Sent requests"), .is_header = true });

				for (const std::string& name : s.requests_sent)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.value = []() { return tr_bpm("Request sent"); };
					item.activate = [&win, raw, state, name]()
					{
						win.ask(QString::fromStdString(name), tr_bpm("Cancel your friend request to %0?").arg(QString::fromStdString(name)), tr_bpm("Cancel Request"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, tr_bpm("Canceling request..."), [name](rpcn::rpcn_client& rpcn)
							{
								return rpcn.remove_friend(name) ? QString() : tr_bpm("An error occurred while trying to cancel the friend request!");
							});
						}, true);
					};
					items.push_back(std::move(item));
				}
			}

			if (!s.blocked.empty())
			{
				items.push_back({ .label = tr_bpm("Blocked users"), .is_header = true });

				for (const std::string& name : s.blocked)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.value = []() { return tr_bpm("Blocked"); };
					items.push_back(std::move(item));
				}
			}

			if (!s.history.empty())
			{
				items.push_back({ .label = tr_bpm("Recently met players"), .is_header = true });

				for (const auto& [name, description] : s.history)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.description = QString::fromStdString(description);
					item.activate = [&win, raw, state, name]()
					{
						win.ask(QString::fromStdString(name), tr_bpm("Send a friend request to %0?").arg(QString::fromStdString(name)), tr_bpm("Send Request"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, tr_bpm("Sending friend request..."), [name](rpcn::rpcn_client& rpcn) { return add_friend_error(rpcn, name); });
						});
					};
					items.push_back(std::move(item));
				}
			}

			return items;
		});

		page->add_button(button::triangle, tr_bpm("Add Friend"), [&win, raw, state]()
		{
			ask_username(win, tr_bpm("Add Friend"), tr_bpm("Username of the friend:"), {}, [&win, raw, state](const std::string& name)
			{
				friend_action(win, raw, state, tr_bpm("Sending friend request..."), [name](rpcn::rpcn_client& rpcn) { return add_friend_error(rpcn, name); });
			});
		});

		page->add_button(button::square, tr_bpm("Refresh"), [&win, raw, state]()
		{
			win.run_async<std::shared_ptr<friends_state>>(tr_bpm("Loading friends..."), []() { return fetch_friends(); }, [raw, state](std::shared_ptr<friends_state> s)
			{
				state->data = std::move(s);
				if (state->alive) raw->rebuild();
			});
		});

		win.run_async<std::shared_ptr<friends_state>>(tr_bpm("Connecting to RPCN..."), []() { return fetch_friends(); }, [raw, state](std::shared_ptr<friends_state> s)
		{
			state->data = std::move(s);
			if (!state->alive) return;
			raw->set_empty_text(tr_bpm("You have no friends yet. Add friends with Triangle."));
			raw->rebuild();
		});

		return page;
	}
}
