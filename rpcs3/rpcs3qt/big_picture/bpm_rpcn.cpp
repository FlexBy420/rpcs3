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
			error = QCoreApplication::translate("trophy_manager_dialog", "Failed to connect to RPCN server:\n%0").arg(QString::fromStdString(rpcn::rpcn_state_to_string(result)));
			return nullptr;
		}

		if (authenticate)
		{
			if (const auto result = rpcn->wait_for_authentified(); result != rpcn::rpcn_state::failure_no_failure)
			{
				error = QCoreApplication::translate("rpcn_account_dialog", "Failed to authentify to RPCN:\n%0").arg(QString::fromStdString(rpcn::rpcn_state_to_string(result)));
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
			.validate = [](const QString& text) -> QString { return text.isEmpty() ? QCoreApplication::translate("rpcn_ask_password_dialog", "You need to enter a password!") : QString(); },
			.accepted = [&win, title, done = std::move(done)](const QString& first)
			{
				win.ask_text({
					.title = title,
					.description = QCoreApplication::translate("bpm", "Please enter the password again."),
					.password = true,
					.max_length = 128,
					.validate = [first](const QString& text) -> QString { return text != first ? QCoreApplication::translate("rpcn_ask_password_dialog", "The two passwords you entered don't match!") : QString(); },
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
				return validate_rpcn_username(text.toStdString()) ? QString() : QCoreApplication::translate("rpcn_account_edit_dialog", "Username must be between 3 and 16 characters and can only contain '-', '_' or alphanumeric characters.");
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
			.validate = [](const QString& text) -> QString { return validate_email(text.toStdString()) ? QString() : QCoreApplication::translate("bpm", "This is not a valid email address."); },
			.accepted = [&win, title, done = std::move(done)](const QString& first)
			{
				win.ask_text({
					.title = title,
					.description = QCoreApplication::translate("bpm", "Please enter the email address again."),
					.max_length = 256,
					.validate = [first](const QString& text) -> QString { return text != first ? QCoreApplication::translate("rpcn_ask_email_dialog", "The two emails you entered don't match!") : QString(); },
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
				return validate_token(text.toUpper().toStdString()) ? QString() : QCoreApplication::translate("rpcn_account_edit_dialog", "The token you have received should be 16 characters long and contain only 0-9 A-F.");
			},
			.accepted = [done = std::move(done)](const QString& text) { done(text.toUpper().toStdString()); },
		});
	}

	static void create_account(window& win)
	{
		ask_username(win, QCoreApplication::translate("rpcn_account_dialog", "RPCN: Account Creation"), QCoreApplication::translate("bpm", "Please enter your username.\n\nNote that these restrictions apply:\n- Username must be between 3 and 16 characters\n- Username can only contain a-z A-Z 0-9 '-' '_'\n- Username is case sensitive"), {},
			[&win](const std::string& username)
		{
			ask_password(win, QCoreApplication::translate("rpcn_account_dialog", "RPCN: Account Creation"), QCoreApplication::translate("bpm", "Please choose your password."), [&win, username](const std::string& password)
			{
				ask_email(win, QCoreApplication::translate("rpcn_account_dialog", "RPCN: Account Creation"), QCoreApplication::translate("bpm", "An email address is required, please note:\n- A valid email is needed to receive the token that validates your account.\n- Your email won't be used for anything beyond sending you this token or the password reset token."),
					[&win, username, password](const std::string& email)
				{
					win.ask(QCoreApplication::translate("rpcn_account_dialog", "RPCN: Account Creation"), QCoreApplication::translate("bpm", "You are about to create an account with:\n- Username: %0\n- Email: %1\n\nIs this correct?").arg(QString::fromStdString(username)).arg(QString::fromStdString(email)), QCoreApplication::translate("bpm", "Create"),
						[&win, username, password, email]()
					{
						win.run_async<rpcn_result>(QCoreApplication::translate("bpm", "Creating your account..."), [username, password, email]()
						{
							rpcn_result result;
							const auto rpcn = connect_rpcn(result.error, false);
							if (!rpcn) return result;

							if (const auto error = rpcn->create_user(username, password, username, "https://rpcs3.net/cdn/netplay/DefaultAvatar.png", email); error != rpcn::ErrorType::NoError)
							{
								QString message;
								switch (error)
								{
								case rpcn::ErrorType::CreationExistingUsername: message = QCoreApplication::translate("rpcn_account_dialog", "An account with that username already exists!"); break;
								case rpcn::ErrorType::CreationBannedEmailProvider: message = QCoreApplication::translate("rpcn_account_dialog", "This email provider is banned!"); break;
								case rpcn::ErrorType::CreationExistingEmail: message = QCoreApplication::translate("rpcn_account_dialog", "An account with that email already exists!"); break;
								case rpcn::ErrorType::CreationError: message = QCoreApplication::translate("rpcn_account_dialog", "Unknown creation error!"); break;
								default: message = QCoreApplication::translate("rpcn_account_dialog", "Unknown error"); break;
								}
								result.error = QCoreApplication::translate("rpcn_account_dialog", "Failed to create the account:\n%0").arg(message);
							}

							return result;
						}, [&win, username, password](rpcn_result result)
						{
							if (!result.error.isEmpty())
							{
								show_result(win, QCoreApplication::translate("rpcn_account_dialog", "Error Creating Account!"), result);
								return;
							}

							g_cfg_rpcn.set_npid(username);
							g_cfg_rpcn.set_password(password);
							g_cfg_rpcn.save();

							ask_token(win, QCoreApplication::translate("bpm", "Account Created"), QCoreApplication::translate("bpm", "Your account has been created successfully!\nYour account authentification was saved.\nNow all you need is to enter the token that was sent to your email.\nYou can skip this step by leaving it empty and entering it later."), true,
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
		ask_token(win, QCoreApplication::translate("rpcn_account_edit_dialog", "RPCN: Change Password"), QCoreApplication::translate("rpcn_account_edit_dialog", "Please enter the password reset token you received:"), false, [&win, username](const std::string& token)
		{
			ask_password(win, QCoreApplication::translate("rpcn_account_edit_dialog", "RPCN: Change Password"), QCoreApplication::translate("rpcn_account_edit_dialog", "Please enter your new password:"), [&win, username, token](const std::string& password)
			{
				win.run_async<rpcn_result>(QCoreApplication::translate("bpm", "Changing your password..."), [username, token, password]()
				{
					rpcn_result result;
					const auto rpcn = connect_rpcn(result.error, false);
					if (!rpcn) return result;

					if (const auto error = rpcn->reset_password(username, token, password); error != rpcn::ErrorType::NoError)
					{
						QString message;
						switch (error)
						{
						case rpcn::ErrorType::Invalid: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The server has no email verification and doesn't support password changes!"); break;
						case rpcn::ErrorType::DbFail: message = QCoreApplication::translate("rpcn_account_edit_dialog", "A database related error happened on the server!"); break;
						case rpcn::ErrorType::TooSoon: message = QCoreApplication::translate("rpcn_account_edit_dialog", "You can only ask for a reset password token once every 24 hours!"); break;
						case rpcn::ErrorType::EmailFail: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The mail couldn't be sent successfully!"); break;
						case rpcn::ErrorType::LoginError: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The username/token pair is invalid!"); break;
						default: message = QCoreApplication::translate("rpcn_account_dialog", "Unknown error"); break;
						}
						result.error = QCoreApplication::translate("rpcn_account_edit_dialog", "Failed to change the password:\n%0").arg(message);
						return result;
					}

					result.info = QCoreApplication::translate("rpcn_account_edit_dialog", "Your password has been successfully changed!");
					return result;
				}, [&win, password](rpcn_result result)
				{
					if (result.error.isEmpty())
					{
						g_cfg_rpcn.set_password(password);
						g_cfg_rpcn.save();
					}

					show_result(win, QCoreApplication::translate("rpcn_account_edit_dialog", "RPCN: Change Password"), result);
				});
			});
		});
	}

	static void change_password(window& win)
	{
		ask_username(win, QCoreApplication::translate("rpcn_account_edit_dialog", "RPCN: Change Password"), QCoreApplication::translate("rpcn_account_edit_dialog", "Please confirm your username:"), QString::fromStdString(g_cfg_rpcn.get_npid()), [&win](const std::string& username)
		{
			std::vector<dialog_button> buttons;
			buttons.push_back({ QCoreApplication::translate("bpm", "Cancel"), nullptr });
			buttons.push_back({ QCoreApplication::translate("bpm", "No"), [&win, username]()
			{
				ask_email(win, QCoreApplication::translate("rpcn_account_edit_dialog", "RPCN: Change Password"), QCoreApplication::translate("rpcn_account_edit_dialog", "Please enter the email you used to create the account:"), [&win, username](const std::string& email)
				{
					win.run_async<rpcn_result>(QCoreApplication::translate("bpm", "Sending the password reset token..."), [username, email]()
					{
						rpcn_result result;
						const auto rpcn = connect_rpcn(result.error, false);
						if (!rpcn) return result;

						if (const auto error = rpcn->send_reset_token(username, email); error != rpcn::ErrorType::NoError)
						{
							QString message;
							switch (error)
							{
							case rpcn::ErrorType::Invalid: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The server has no email verification and doesn't support password changes!"); break;
							case rpcn::ErrorType::DbFail: message = QCoreApplication::translate("rpcn_account_edit_dialog", "A database related error happened on the server!"); break;
							case rpcn::ErrorType::TooSoon: message = QCoreApplication::translate("rpcn_account_edit_dialog", "You can only ask for a reset password token once every 24 hours!"); break;
							case rpcn::ErrorType::EmailFail: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The mail couldn't be sent successfully!"); break;
							case rpcn::ErrorType::LoginError: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The username/email pair is invalid!"); break;
							default: message = QCoreApplication::translate("rpcn_account_edit_dialog", "Unknown error!"); break;
							}
							result.error = QCoreApplication::translate("rpcn_account_edit_dialog", "Failed to send the password reset token:\n%0").arg(message);
							return result;
						}

						result.info = QCoreApplication::translate("rpcn_account_edit_dialog", "The reset password token has successfully been sent!");
						return result;
					}, [&win, username](rpcn_result result)
					{
						show_result(win, QCoreApplication::translate("bpm", "Password Reset Token"), result, [&win, username]() { reset_password(win, username); });
					});
				});
			} });
			buttons.push_back({ QCoreApplication::translate("bpm", "Yes"), [&win, username]() { reset_password(win, username); } });

			win.push_page(std::make_unique<message_dialog>(win, QCoreApplication::translate("rpcn_account_edit_dialog", "RPCN: Change Password"),
				QCoreApplication::translate("bpm", "Do you already have a reset password token?\nNote that the reset password token is different from the email verification token."), std::move(buttons), 0));
		});
	}

	std::unique_ptr<page> make_rpcn_page(window& win)
	{
		g_cfg_rpcn.load();

		auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "RPCN"), QT_TRANSLATE_NOOP("bpm", "Online play"));

		page->set_builder([&win]()
		{
			std::vector<list_item> items;

			items.push_back({ .label = QCoreApplication::translate("bpm", "Server"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Server");
				item.description = QCoreApplication::translate("bpm", "The RPCN server used for online play.");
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
				item.label = QCoreApplication::translate("bpm", "Add server...");
				item.activate = [&win]()
				{
					win.ask_text({
						.title = QCoreApplication::translate("bpm", "Add Server"),
						.description = QCoreApplication::translate("bpm", "Description of the server:"),
						.max_length = 64,
						.validate = [](const QString& text) -> QString { return text.trimmed().isEmpty() ? QCoreApplication::translate("bpm", "The description can't be empty.") : QString(); },
						.accepted = [&win](const QString& description)
						{
							win.ask_text({
								.title = QCoreApplication::translate("bpm", "Add Server"),
								.description = QCoreApplication::translate("bpm", "Host of the server (e.g. np.rpcs3.net):"),
								.max_length = 256,
								.validate = [](const QString& text) -> QString { return text.trimmed().isEmpty() ? QCoreApplication::translate("bpm", "The host can't be empty.") : QString(); },
								.accepted = [&win, description](const QString& host)
								{
									if (!g_cfg_rpcn.add_host(description.trimmed().toStdString(), host.trimmed().toStdString()))
									{
										win.show_message(QCoreApplication::translate("clans_settings_dialog", "Existing Server"), QCoreApplication::translate("clans_settings_dialog", "You already have a server with this description & hostname in the list."), true);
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
				item.label = QCoreApplication::translate("bpm", "Remove server");
				item.is_danger = true;
				item.activate = [&win]()
				{
					const std::string host = g_cfg_rpcn.get_host();

					for (const auto& [desc, h] : g_cfg_rpcn.get_hosts())
					{
						if (h != host) continue;

						win.ask(QCoreApplication::translate("bpm", "Remove Server"), QCoreApplication::translate("bpm", "Remove the server \"%0\" (%1)?").arg(QString::fromStdString(desc)).arg(QString::fromStdString(h)), QCoreApplication::translate("bpm", "Remove"), [desc, h]()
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

			items.push_back({ .label = QCoreApplication::translate("bpm", "Account"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Username");
				item.description = QCoreApplication::translate("bpm", "The username (NPID) of your RPCN account.");
				item.value = []()
				{
					const std::string npid = g_cfg_rpcn.get_npid();
					return npid.empty() ? QStringLiteral("-") : QString::fromStdString(npid);
				};
				item.activate = [&win]()
				{
					ask_username(win, QCoreApplication::translate("rpcn_ask_token_dialog", "RPCN: Username"), QCoreApplication::translate("bpm", "Username of your RPCN account:"), QString::fromStdString(g_cfg_rpcn.get_npid()), [](const std::string& username)
					{
						g_cfg_rpcn.set_npid(username);
						g_cfg_rpcn.save();
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Password");
				item.value = []() { return g_cfg_rpcn.get_password().empty() ? QCoreApplication::translate("bpm", "Not set") : QCoreApplication::translate("bpm", "Saved"); };
				item.activate = [&win]()
				{
					ask_password(win, QCoreApplication::translate("rpcn_ask_password_dialog", "RPCN: Password"), QCoreApplication::translate("rpcn_account_edit_dialog", "Please enter your password:"), [&win](const std::string& password)
					{
						g_cfg_rpcn.set_password(password);
						g_cfg_rpcn.save();
						win.show_message(QCoreApplication::translate("rpcn_account_edit_dialog", "RPCN Password Saved"), QCoreApplication::translate("rpcn_account_edit_dialog", "Your password was saved successfully!"));
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Token");
				item.description = QCoreApplication::translate("bpm", "The token you received by email when you created your account.");
				item.value = []()
				{
					const std::string token = g_cfg_rpcn.get_token();
					return token.empty() ? QCoreApplication::translate("bpm", "Not set") : QString::fromStdString(token);
				};
				item.activate = [&win]()
				{
					ask_token(win, QCoreApplication::translate("bpm", "RPCN: Token"), QCoreApplication::translate("bpm", "The token you have received by email:"), true, [](const std::string& token)
					{
						g_cfg_rpcn.set_token(token);
						g_cfg_rpcn.save();
					});
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Create account");
				item.description = QCoreApplication::translate("bpm", "Creates a new RPCN account. You need a valid email address to receive the token that activates the account.");
				item.activate = [&win]() { create_account(win); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Test account");
				item.description = QCoreApplication::translate("bpm", "Logs in to the server to check your account.");
				item.activate = [&win]()
				{
					win.run_async<rpcn_result>(QCoreApplication::translate("bpm", "Connecting to RPCN..."), []()
					{
						rpcn_result result;
						if (connect_rpcn(result.error, true))
						{
							result.info = QCoreApplication::translate("rpcn_account_dialog", "Your account is valid!");
						}
						return result;
					}, [&win](rpcn_result result) { show_result(win, QCoreApplication::translate("bpm", "RPCN Account"), result); });
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Resend token");
				item.description = QCoreApplication::translate("bpm", "Sends the token that activates your account to your email address again.");
				item.activate = [&win]()
				{
					const std::string npid = g_cfg_rpcn.get_npid();
					const std::string password = g_cfg_rpcn.get_password();

					if (npid.empty() || password.empty())
					{
						win.show_message(QCoreApplication::translate("rpcn_account_edit_dialog", "Missing Input"), QCoreApplication::translate("rpcn_account_edit_dialog", "You need to enter a username and a password!"), true);
						return;
					}

					win.run_async<rpcn_result>(QCoreApplication::translate("bpm", "Sending the token..."), [npid, password]()
					{
						rpcn_result result;
						const auto rpcn = connect_rpcn(result.error, false);
						if (!rpcn) return result;

						if (const auto error = rpcn->resend_token(npid, password); error != rpcn::ErrorType::NoError)
						{
							QString message;
							switch (error)
							{
							case rpcn::ErrorType::Invalid: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The server has no email verification and doesn't need a token!"); break;
							case rpcn::ErrorType::DbFail: message = QCoreApplication::translate("rpcn_account_edit_dialog", "A database related error happened on the server!"); break;
							case rpcn::ErrorType::TooSoon: message = QCoreApplication::translate("rpcn_account_edit_dialog", "You can only ask for a token mail once every 24 hours!"); break;
							case rpcn::ErrorType::EmailFail: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The mail couldn't be sent successfully!"); break;
							case rpcn::ErrorType::LoginError: message = QCoreApplication::translate("rpcn_account_edit_dialog", "The username/password pair is invalid!"); break;
							default: message = QCoreApplication::translate("rpcn_account_dialog", "Unknown error"); break;
							}
							result.error = QCoreApplication::translate("rpcn_account_edit_dialog", "Failed to send the token:\n%0").arg(message);
							return result;
						}

						result.info = QCoreApplication::translate("rpcn_account_edit_dialog", "Your token was successfully resent to the email associated with your account!");
						return result;
					}, [&win](rpcn_result result) { show_result(win, QCoreApplication::translate("rpcn_account_edit_dialog", "Resend Token"), result); });
				};
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Change password");
				item.description = QCoreApplication::translate("bpm", "Changes your password with a password reset token that is sent to your email address.");
				item.activate = [&win]() { change_password(win); };
				items.push_back(std::move(item));
			}

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Delete account");
				item.description = QCoreApplication::translate("bpm", "Deleting your account will blacklist your username and email for 3 months.");
				item.is_danger = true;
				item.activate = [&win]()
				{
					const QString npid = QString::fromStdString(g_cfg_rpcn.get_npid());

					if (npid.isEmpty() || g_cfg_rpcn.get_password().empty())
					{
						win.show_message(QCoreApplication::translate("rpcn_account_edit_dialog", "Account Not Configured"), QCoreApplication::translate("rpcn_account_edit_dialog", "Please configure your account in the settings before deleting it."), true);
						return;
					}

					win.ask_text({
						.title = QCoreApplication::translate("rpcn_confirm_delete_dialog", "Confirm Account Deletion"),
						.description = QCoreApplication::translate("bpm", "Are you sure you want to delete RPCN account \"%0\"?\n\nImportant:\nDeleting your account will blacklist your username and email for 3 months.\nTo confirm, type your username.").arg(npid),
						.max_length = 16,
						.validate = [npid](const QString& text) -> QString { return text != npid ? QCoreApplication::translate("bpm", "The username doesn't match.") : QString(); },
						.accepted = [&win](const QString&)
						{
							win.run_async<rpcn_result>(QCoreApplication::translate("bpm", "Deleting your account..."), []()
							{
								rpcn_result result;
								const auto rpcn = connect_rpcn(result.error, false);
								if (!rpcn) return result;

								if (const auto error = rpcn->delete_account(); error != rpcn::ErrorType::NoError)
								{
									QString message;
									switch (error)
									{
									case rpcn::ErrorType::LoginError: message = QCoreApplication::translate("rpcn_confirm_delete_dialog", "Invalid login or password."); break;
									case rpcn::ErrorType::LoginAlreadyLoggedIn: message = QCoreApplication::translate("rpcn_confirm_delete_dialog", "Cannot delete a currently logged-in account."); break;
									default: message = QCoreApplication::translate("rpcn_confirm_delete_dialog", "An unknown error occurred."); break;
									}
									result.error = QCoreApplication::translate("bpm", "Failed to delete the account:\n%0").arg(message);
									return result;
								}

								result.info = QCoreApplication::translate("rpcn_confirm_delete_dialog", "Your account has been successfully deleted.");
								return result;
							}, [&win](rpcn_result result) { show_result(win, QCoreApplication::translate("rpcn_account_edit_dialog", "Delete Account"), result); });
						},
					});
				};
				items.push_back(std::move(item));
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Friends"), .is_header = true });

			{
				list_item item;
				item.label = QCoreApplication::translate("bpm", "Friends");
				item.description = QCoreApplication::translate("bpm", "Your friends, friend requests, blocked users and the players you met recently.");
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
				win.show_message(QCoreApplication::translate("bpm", "RPCN"), result.error, true);
			}

			// Reload the lists
			win.run_async<std::shared_ptr<friends_state>>(QCoreApplication::translate("bpm", "Loading friends..."), []() { return fetch_friends(); }, [page, state](std::shared_ptr<friends_state> s)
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
			return QCoreApplication::translate("bpm", "An error occurred while trying to send the friend request.");
		}

		switch (*error)
		{
		case rpcn::ErrorType::NoError: return {};
		case rpcn::ErrorType::NotFound: return QCoreApplication::translate("bpm", "User \"%0\" was not found.").arg(QString::fromStdString(name));
		case rpcn::ErrorType::AlreadyFriend: return QCoreApplication::translate("bpm", "You are already friends with \"%0\".").arg(QString::fromStdString(name));
		case rpcn::ErrorType::Blocked: return QCoreApplication::translate("rpcn_friends_dialog", "You or the other user have the other blocked.");
		default: return QCoreApplication::translate("rpcn_confirm_delete_dialog", "An unknown error occurred.");
		}
	}

	std::unique_ptr<page> make_rpcn_friends_page(window& win)
	{
		auto page = std::make_unique<list_page>(win, QT_TRANSLATE_NOOP("bpm", "Friends"), QString::fromStdString(g_cfg_rpcn.get_npid()));
		list_page* raw = page.get();

		auto state = std::make_shared<friends_ctx>();
		page->set_on_close([state]() { state->alive = false; });

		page->set_empty_text(QT_TRANSLATE_NOOP("bpm", "Loading friends..."));
		page->set_builder([&win, raw, state]()
		{
			std::vector<list_item> items;
			const friends_state& s = *state->data;

			if (!s.loaded)
			{
				if (!s.error.isEmpty())
				{
					items.push_back({ .label = QCoreApplication::translate("bpm", "Could not load your friends"), .description = s.error });
				}
				return items;
			}

			items.push_back({ .label = QCoreApplication::translate("bpm", "Friends (%0)").arg(s.friends.size()), .is_header = true });

			for (const auto& [name, data] : s.friends)
			{
				list_item item;
				item.label = QString::fromStdString(name);
				item.value = [online = data.online, title = QString::fromStdString(data.pr_title)]()
				{
					if (!online) return QCoreApplication::translate("bpm", "Offline");
					return title.isEmpty() ? QCoreApplication::translate("bpm", "Online") : QCoreApplication::translate("bpm", "Playing %0").arg(title);
				};
				item.activate = [&win, raw, state, name]()
				{
					win.ask(QString::fromStdString(name), QCoreApplication::translate("bpm", "Remove %0 from your friends?").arg(QString::fromStdString(name)), QCoreApplication::translate("bpm", "Remove Friend"), [&win, raw, state, name]()
					{
						friend_action(win, raw, state, QCoreApplication::translate("bpm", "Removing friend..."), [name](rpcn::rpcn_client& rpcn)
						{
							return rpcn.remove_friend(name) ? QString() : QCoreApplication::translate("rpcn_friends_dialog", "An error occurred while trying to remove a friend!");
						});
					}, true);
				};
				items.push_back(std::move(item));
			}

			if (!s.requests_received.empty())
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "Friend requests"), .is_header = true });

				for (const std::string& name : s.requests_received)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.value = []() { return QCoreApplication::translate("bpm", "Wants to be your friend"); };
					item.activate = [&win, raw, state, name]()
					{
						std::vector<dialog_button> buttons;
						buttons.push_back({ QCoreApplication::translate("bpm", "Cancel"), nullptr });
						buttons.push_back({ QCoreApplication::translate("bpm", "Reject"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, QCoreApplication::translate("bpm", "Rejecting request..."), [name](rpcn::rpcn_client& rpcn)
							{
								return rpcn.remove_friend(name) ? QString() : QCoreApplication::translate("rpcn_friends_dialog", "An error occurred while trying to reject the friend request!");
							});
						}, button_style::danger });
						buttons.push_back({ QCoreApplication::translate("bpm", "Accept"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, QCoreApplication::translate("bpm", "Accepting request..."), [name](rpcn::rpcn_client& rpcn) { return add_friend_error(rpcn, name); });
						}, button_style::primary });

						win.push_page(std::make_unique<message_dialog>(win, QString::fromStdString(name), QCoreApplication::translate("bpm", "%0 wants to be your friend.").arg(QString::fromStdString(name)), std::move(buttons), 0));
					};
					items.push_back(std::move(item));
				}
			}

			if (!s.requests_sent.empty())
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "Sent requests"), .is_header = true });

				for (const std::string& name : s.requests_sent)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.value = []() { return QCoreApplication::translate("bpm", "Request sent"); };
					item.activate = [&win, raw, state, name]()
					{
						win.ask(QString::fromStdString(name), QCoreApplication::translate("bpm", "Cancel your friend request to %0?").arg(QString::fromStdString(name)), QCoreApplication::translate("bpm", "Cancel Request"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, QCoreApplication::translate("bpm", "Canceling request..."), [name](rpcn::rpcn_client& rpcn)
							{
								return rpcn.remove_friend(name) ? QString() : QCoreApplication::translate("bpm", "An error occurred while trying to cancel the friend request!");
							});
						}, true);
					};
					items.push_back(std::move(item));
				}
			}

			if (!s.blocked.empty())
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "Blocked users"), .is_header = true });

				for (const std::string& name : s.blocked)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.value = []() { return QCoreApplication::translate("bpm", "Blocked"); };
					items.push_back(std::move(item));
				}
			}

			if (!s.history.empty())
			{
				items.push_back({ .label = QCoreApplication::translate("bpm", "Recently met players"), .is_header = true });

				for (const auto& [name, description] : s.history)
				{
					list_item item;
					item.label = QString::fromStdString(name);
					item.description = QString::fromStdString(description);
					item.activate = [&win, raw, state, name]()
					{
						win.ask(QString::fromStdString(name), QCoreApplication::translate("bpm", "Send a friend request to %0?").arg(QString::fromStdString(name)), QCoreApplication::translate("bpm", "Send Request"), [&win, raw, state, name]()
						{
							friend_action(win, raw, state, QCoreApplication::translate("bpm", "Sending friend request..."), [name](rpcn::rpcn_client& rpcn) { return add_friend_error(rpcn, name); });
						});
					};
					items.push_back(std::move(item));
				}
			}

			return items;
		});

		page->add_button(button::triangle, QT_TRANSLATE_NOOP("bpm", "Add Friend"), [&win, raw, state]()
		{
			ask_username(win, QCoreApplication::translate("rpcn_friends_dialog", "Add Friend"), QCoreApplication::translate("bpm", "Username of the friend:"), {}, [&win, raw, state](const std::string& name)
			{
				friend_action(win, raw, state, QCoreApplication::translate("bpm", "Sending friend request..."), [name](rpcn::rpcn_client& rpcn) { return add_friend_error(rpcn, name); });
			});
		});

		page->add_button(button::square, QT_TRANSLATE_NOOP("bpm", "Refresh"), [&win, raw, state]()
		{
			win.run_async<std::shared_ptr<friends_state>>(QCoreApplication::translate("bpm", "Loading friends..."), []() { return fetch_friends(); }, [raw, state](std::shared_ptr<friends_state> s)
			{
				state->data = std::move(s);
				if (state->alive) raw->rebuild();
			});
		});

		win.run_async<std::shared_ptr<friends_state>>(QCoreApplication::translate("bpm", "Connecting to RPCN..."), []() { return fetch_friends(); }, [raw, state](std::shared_ptr<friends_state> s)
		{
			state->data = std::move(s);
			if (!state->alive) return;
			raw->set_empty_text(QT_TRANSLATE_NOOP("bpm", "You have no friends yet. Add friends with Triangle."));
			raw->rebuild();
		});

		return page;
	}
}
